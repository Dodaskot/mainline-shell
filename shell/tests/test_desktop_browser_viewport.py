#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive the native Browser and its Chromium CSS resize/interaction fixture."""
import argparse
from contextlib import ExitStack, closing
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import select
import subprocess
import threading
import time
from urllib.parse import parse_qs, urlsplit

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_desktop_fractional_scale import committed_buffers, foreground_samples
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


OUTPUT = "HEADLESS-1"
APP_ID = "org.dodaskot.MainlineShell.Browser"
COMPACT = (24, 86, 134)
WIDE = (21, 128, 61)
DOWNLOAD = b"Native Browser viewport download fixture\n"
KEYS = {symbol: code for row, start in (("1234567890", 2), ("qwertyuiop", 16),
                                       ("asdfghjkl", 30), ("zxcvbnm", 44))
        for code, symbol in enumerate(row, start)}
KEYS.update({"-": 12, ".": 52, "/": 53, ":": 39, "\n": 28})
PAGE = b"""<!doctype html>
<meta name=viewport content="width=device-width, initial-scale=1">
<title>Responsive Browser Fixture</title>
<style>
  body {margin:0;min-height:220vh;background:#185686;color:white;font:16px sans-serif}
  @media(min-width:1000px) {body{background:#15803d}}
  input,a {box-sizing:border-box;position:fixed;right:24px;width:160px;height:40px}
  input {bottom:90px}
  a {bottom:20px;display:grid;place-items:center;background:white;color:#1d124d}
  .download {bottom:160px}
  #size {position:fixed;top:24px;left:30px}
</style>
<p id=size></p><input id=entry aria-label="Right edge input"><a href=/right>Right edge link</a>
<a class=download href=/download>Download receipt</a>
<script>
const update = () => {
    const wide = matchMedia('(min-width:1000px)').matches;
    const message = {width:innerWidth,height:innerHeight,wide:Number(wide)};
    document.querySelector('#size').textContent = innerWidth+' x '+innerHeight+' CSS px';
    fetch('/viewport?'+new URLSearchParams(message));
};
addEventListener('resize',update);
addEventListener('load',update);
addEventListener('scroll', () => fetch('/scroll?y='+scrollY));
const entry = document.querySelector('#entry');
entry.addEventListener('focus', () => fetch('/focus'));
entry.addEventListener('input', () => fetch('/input?value='+encodeURIComponent(entry.value)));
addEventListener('pointerdown', event => {
    fetch('/pointer?'+new URLSearchParams({x:event.clientX,y:event.clientY,target:event.target.tagName}));
});
</script>
"""


class LocalPage(BaseHTTPRequestHandler):
    def do_GET(self):
        target = urlsplit(self.path)
        self.server.requests.append((target.path, parse_qs(target.query)))
        if target.path == "/":
            body = PAGE
        elif target.path == "/right":
            body = b'<!doctype html><title>Right edge reached</title><p>Right edge reached</p>'
        elif target.path == "/download":
            body = DOWNLOAD
        elif target.path in ("/tab-red", "/tab-green"):
            color = "#e51e33" if target.path.endswith("red") else "#0fcf59"
            body = (f"<!doctype html><title>{target.path[5:]}</title>"
                    f"<style>html,body{{background:{color};height:100%;margin:0}}</style>"
                    f"<script>addEventListener('pointerdown',()=>fetch('/hit-{target.path[5:]}'));</script>").encode()
        else:
            body = b"ok"
        self.send_response(200)
        if target.path == "/download":
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Disposition", 'attachment; filename="viewport-receipt.txt"')
        else:
            self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass  # Switching tabs can cancel an in-flight fixture event.

    def log_message(self, *_):
        pass


def exercise(stage, artifacts, check_4k, helper=False, density=False, reference=None, theme="daylight",
             fullscreen=False, tab_motion=False, reduced_tab_motion=False):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    settings.mkdir(parents=True, mode=0o700)
    prefs = {"theme": theme, "language": 0, "animation": 5, "effects": 2, "glass_gpu": helper}
    if tab_motion and not reduced_tab_motion:
        prefs["animation"] = 3
    if density:
        prefs["glass_motion"] = False
    (settings / "settings.json").write_text(json.dumps(prefs))
    (settings.parent / "user-dirs.dirs").write_text('XDG_DOWNLOAD_DIR="$HOME/Downloads"\n')
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if helper else "0",
               MAINLINE_SHELL_PROFILE="1",
               WLR_HEADLESS_OUTPUTS="2" if density else "1", GDK_BACKEND="wayland", GTK_USE_PORTAL="0",
               MAINLINE_SHELL_BROWSER_HOST_RULES="MAP * ~NOTFOUND, EXCLUDE 127.0.0.1")
    if fullscreen:
        env["MAINLINE_TEST_IDLE_SECONDS"] = "8"
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus",
                    "--object-path", "/org/a11y/bus", "--method", "org.freedesktop.DBus.Properties.Set",
                    "org.a11y.Status", "IsEnabled", "<true>"], env=env, capture_output=True, check=True, timeout=4)
    Atspi.init()
    root = Atspi.get_desktop(0)
    result = {}
    with ExitStack() as stack:
        if fullscreen:
            from test_mobile_browser import Site, video_fixture
            http = stack.enter_context(ThreadingHTTPServer(("127.0.0.1", 0), Site))
            http.views = []
            http.video = video_fixture(runtime / "fullscreen.mp4")
        else:
            http = stack.enter_context(ThreadingHTTPServer(("127.0.0.1", 0), LocalPage))
        http.requests = []
        stack.callback(lambda: (artifacts / "http-requests.json").write_text(json.dumps(http.requests, indent=2) + "\n"))
        worker = threading.Thread(target=http.serve_forever, daemon=True)
        worker.start()
        stack.callback(http.shutdown)
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                              env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland", server)
        view_size = [2560, 1440]

        def run(*cmd):
            return subprocess.check_output(cmd, env=env, timeout=6)

        def mode(width, height):
            run("wlr-randr", "--output", OUTPUT, "--custom-mode", f"{width}x{height}@60Hz")
            view_size[:] = [width, height]

        if density:
            left_scale, right_x = ("2", 1280) if reference else ("1", 2560)
            run("wlr-randr", "--output", "HEADLESS-2", "--custom-mode", "2560x1440@60Hz", "--scale", left_scale,
                "--pos", "0,0", "--output", OUTPUT, "--custom-mode", "2560x1920@60Hz", "--transform", "90",
                "--scale", "2" if reference else "1.25", "--pos", f"{right_x},0")
            run(lib / "mainline-desktop-control", "focus-output", OUTPUT if reference else "HEADLESS-2")
        else:
            mode(*view_size)
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        app_env = dict(env, MAINLINE_SHELL_SIZE="680x620" if density else "540x520")
        if tab_motion and helper:
            app_env["MAINLINE_MATERIAL_TRACE"] = str(artifacts / "material.log")
        if fullscreen:
            app_env["WAYLAND_DEBUG"] = "client"
        if density:
            app_env.update(WAYLAND_DEBUG="client", MAINLINE_MATERIAL_TRACE=str(artifacts / "material.log"),
                           MAINLINE_MATERIAL_TEXT="ceramic" if helper else "normal")
        app = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "browser"],
                                          app_env, artifacts / "browser.log"))
        control = lib / "mainline-desktop-control"

        def window():
            state = json.loads(run(control, "state"))
            return next((entry for entry in state["windows"] if entry["app"] == APP_ID), None)

        def rect(label):
            row = wait_for(window, label, app)
            return row["rect"]

        def controls(name):
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                root.clear_cache()
                for index in range(root.get_child_count()):
                    instance = root.get_child_at_index(index)
                    for frame in range(instance.get_child_count()):
                        page = instance.get_child_at_index(frame)
                        if page and page.get_name() == "Web browser":
                            page.clear_cache()
                            for n in range(page.get_child_count()):
                                child = page.get_child_at_index(n)
                                if child and child.get_name() == name:
                                    area = child.get_extents(Atspi.CoordType.WINDOW)
                                    if area.width > 0 and area.height > 0:
                                        yield area
            except GLib.Error:
                # The renderer can replace accessible children during a configure.
                return

        def move(x, y):
            extent = view_size
            if density:
                outputs = [entry["rect"] for entry in json.loads(run(control, "state"))["outputs"]]
                extent = (max(rect["x"] + rect["width"] for rect in outputs),
                          max(rect["y"] + rect["height"] for rect in outputs))
            pointer.send(f"move {x} {y} {extent[0]} {extent[1]}")

        def click(x, y):
            move(x, y)
            pointer.send("press")
            pointer.send("release")

        def replay(events):
            for event in events:
                keyboard.stdin.write(event + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"

        def type_text(text):
            events = []
            for char in text:
                code = KEYS[char.lower()]
                if char.isupper() or char == ":":
                    events.append("m 1 0")
                events.extend((f"k {code} 1", f"k {code} 0", "m 0 0"))
            replay(events)

        def shortcut(modifier, code):
            replay((f"m {modifier} 0", f"k {code} 1", f"k {code} 0", "m 0 0"))

        def control_box(name, *, lower=False):
            choose = max if lower else min
            return wait_for(lambda: choose(controls(name), key=lambda box: box.y, default=None), name, app)

        def click_control(name, *, lower=False):
            area = control_box(name, lower=lower)
            w = rect(name)
            click(w["x"] + area.x + area.width // 2, w["y"] + area.y + area.height // 2)
            return area

        def page_box(window_box):
            top = 152 if window_box["width"] < 660 else 104
            return {"x": window_box["x"] + 16, "y": window_box["y"] + top,
                    "width": window_box["width"] - 32, "height": window_box["height"] - top - 16}

        def capture(name, region=None):
            path = artifacts / (name + ".png")
            source = ("-g", region) if region else ("-o", OUTPUT)
            run("grim", "-l", "0" if region else "1", *source, path)
            with Image.open(path) as frame:
                return frame.convert("RGB")

        def page_ready(label, width, height, began):
            def configured():
                row = window()
                return row if row and (row["rect"]["width"], row["rect"]["height"]) == (width, height) else None
            row = wait_for(configured, f"{label} client surface geometry", app)
            box = page_box(row["rect"])
            wide = box["width"] >= 1000
            expected = {"width": [str(box["width"])], "height": [str(box["height"])], "wide": [str(int(wide))]}
            try:
                wait_for(lambda: ("/viewport", expected) in http.requests, f"{label} real Chromium CSS viewport", app)
            except RuntimeError:
                (artifacts / "http-requests.json").write_text(json.dumps(http.requests, indent=2) + "\n")
                capture(f"{label}-failure")
                raise
            color = WIDE if wide else COMPACT
            def visible():
                frame = capture(label)
                samples = (frame.getpixel((box["x"] + x, box["y"] + box["height"] // 3))
                           for x in (100, box["width"] - 100))
                return frame if all(all(abs(c - g) <= 5 for c, g in zip(sample, color)) for sample in samples) else None
            wait_for(visible, f"{label} Chromium media-query repaint", app)
            result[label] = {"window": row["rect"], "viewport": box, "reported": expected,
                             "first_visible_ms": round((time.monotonic() - began) * 1000)}
            return box

        address_name = "Search or type an address"
        control_box("YouTube")
        if tab_motion:
            red, green = (229, 30, 51), (15, 207, 89)
            center = None

            def open_tab(path, color):
                nonlocal center
                click_control(address_name)
                type_text(f"http://127.0.0.1:{http.server_port}/{path}")
                replay(("k 28 1", "k 28 0"))
                box = page_box(rect(path))
                center = box["x"]+box["width"]//2, box["y"]+box["height"]//2
                wait_for(lambda: capture(path).getpixel(center) == color, f"{path} visible", app)

            open_tab("tab-red", red)
            shortcut(4, KEYS["t"])
            control_box("YouTube")
            open_tab("tab-green", green)
            def switch(label, target):
                region = f"{center[0]-24},{center[1]-16} 48x32"
                started = time.monotonic()
                shortcut(4, 15)
                colors = []
                for n in range(16):
                    image = capture(f"{label}-{n:02}", region)
                    colors.append({"ms": round((time.monotonic()-started)*1000), "rgb": image.getpixel((24, 16))})
                wait_for(lambda: capture(label+"-settled").getpixel(center) == target, f"{label} settled", app)
                mixed = set()
                for frame in colors:
                    pixel = frame["rgb"]
                    ratio = (pixel[1]-red[1])/(green[1]-red[1])
                    candidate = tuple(round(a+(b-a)*ratio) for a,b in zip(red,green))
                    if .07 < ratio < .93 and max(abs(a-b) for a,b in zip(pixel,candidate)) < 12:
                        mixed.add(pixel)
                assert (len(mixed)>=1 if not reduced_tab_motion else not mixed), colors
                return {"colors": colors, "composited_colors": sorted(mixed)}

            result["back_to_red"] = switch("red-between", red)
            result["forward_to_green"] = switch("green-between", green)
            click(*center)
            wait_for(lambda: ("/hit-green", {}) in http.requests, "input reaches the restored real tab", app)
            if helper:
                wait_for(lambda: re.search(r"^browser-tab-count \d+ \d+ masked GG$",
                                           (artifacts / "material.log").read_text(), re.M),
                         "the tab counter uses shared masked glass", app)
            result["target_received_input"] = True
            result["reduced_motion"] = reduced_tab_motion
            (artifacts / "tab-motion.json").write_text(json.dumps(result, indent=2) + "\n")
            return

        if density:
            trace = artifacts / "browser.log"
            material = artifacts / "material.log"

            def sample(output, percentage):
                def ready():
                    view = window()
                    if not view or view["output"] != output:
                        return None
                    log = trace.read_text()
                    frames = committed_buffers(log)
                    if not frames or (helper and ("glass on the GPU:" not in log or len(frames) < 3)):
                        return None
                    frame = frames[-1]
                    expected = tuple((size * percentage + 50) // 100 for size in (680, 620))
                    return frame if frame["preferred_scale"] == percentage * 120 // 100 and frame["shm"] == expected else None
                return wait_for(ready, f"Browser on {output}, {percentage}%", app)

            buffers = {}
            if not reference:
                buffers[100] = sample("HEADLESS-2", 100)
                run(control, "window", str(window()["id"]), "move", OUTPUT)
                buffers[125] = sample(OUTPUT, 125)
                run("wlr-randr", "--output", OUTPUT, "--scale", "1.5")
                buffers[150] = sample(OUTPUT, 150)
                run("wlr-randr", "--output", OUTPUT, "--scale", "2")
            buffers[200] = sample(OUTPUT, 200)
            output = next(o["rect"] for o in json.loads(run(control, "state"))["outputs"] if o["name"] == OUTPUT)
            target = output["x"] + 140, output["y"] + 300
            current = rect("Browser")
            if (current["x"], current["y"]) != target:
                before = trace.read_text().count(".move(wl_seat")
                move(current["x"] + 78, current["y"] + 20)
                pointer.send("press")
                wait_for(lambda: trace.read_text().count(".move(wl_seat") > before, "Browser move request", app)
                run(control, "state")
                move(target[0] + 78, target[1] + 20)
                pointer.send("release")
                wait_for(lambda: (window()["rect"]["x"], window()["rect"]["y"]) == target,
                         "matching Browser capture position", app)
            move(output["x"] + 80, output["y"] + 80)

            shortcuts = ("YouTube", "Wikipedia", "GitHub", "Google")
            fields = {"Toolbar address": control_box(address_name),
                      "Start address": control_box(address_name, lower=True)}
            boxes = {name: control_box(name) for name in (*shortcuts, "Home", "Close window")}
            assert fields["Toolbar address"].y < fields["Start address"].y
            assert all(area.height == 40 for area in fields.values()) and boxes["Close window"].height == 40
            bounds = rect("Browser")
            capture("browser")
            regions, expected = {}, {}
            for name in shortcuts:
                b = boxes[name]
                regions[name] = (2 * (b.x + 6), 2 * (b.y + 55), 2 * (b.x + b.width - 6), 2 * (b.y + 81))
                expected[2 * (b.x + 8), 2 * (b.y + 58), 36] = name
            for name, field in fields.items():
                regions[name] = (2 * (field.x + 32), 2 * (field.y + 6),
                                 2 * (field.x + min(field.width - 7, 235)), 2 * (field.y + 35))
                expected[2 * (field.x + 36), 2 * field.y, 80] = name
            for name in ("Home", "Close window"):
                b = boxes[name]
                regions[name] = (2 * (b.x + 8), 2 * (b.y + 8), 2 * (b.x + 32), 2 * (b.y + 32))
            labels, scales = {}, set()
            for line in material.read_text().splitlines():
                if line.startswith("browser-foreground "):
                    _, x, y, width, height, scale, face, digest = line.split()
                    scales.add(float(scale))
                    name = expected.get((int(x), int(y), int(height)))
                    if name and float(scale) == 2:
                        labels[name] = [int(width), face, digest]
            assert set(labels) == set(expected.values()), labels
            assert {percentage / 100 for percentage in buffers} <= scales, scales

            def entries():
                found = []
                for line in material.read_text().splitlines():
                    if line.startswith("browser-entry "):
                        _, x, y, width, height, scale, origin, caret, anchor, thickness, digest = line.split()
                        found.append({"box": list(map(int, (x, y, width, height))), "scale": float(scale),
                                      "origin": int(origin), "caret": int(caret), "anchor": int(anchor),
                                      "thickness": int(thickness), "digest": digest})
                return found

            def visible_caret(name, caret):
                x, y, _, _ = caret["box"]
                x += 2 * (bounds["x"] - output["x"]) + caret["origin"] + caret["caret"]
                y += 2 * (bounds["y"] - output["y"]) + 20
                area = (x - 3, y, x + 5, y + 40)
                previous = capture(f"caret-reference-{name}").crop(area)

                def blink():
                    now = capture(f"caret-blink-{name}").crop(area)
                    diff = ImageChops.difference(previous, now)
                    columns = [i for i in range(diff.width)
                               if sum(max(diff.getpixel((i, j))) > 22 for j in range(diff.height)) >= 30]
                    return columns if columns == [3, 4] else None

                return wait_for(blink, f"two painted caret pixels in {name}", app)

            edits = {}
            for name, lower, text in (("Toolbar address", False, "fixture"), ("Start address", True, "middle")):
                area = click_control(address_name, lower=lower)
                base_count = len(entries())
                type_text(text)
                wait_for(lambda: (lines := entries()) and len(lines) > base_count and lines[-1]["caret"] > 55,
                         "typed text in Browser address", app)
                shortcut(4, KEYS["a"])
                selected = wait_for(lambda: (lines := entries()) and lines[-1]["anchor"] != lines[-1]["caret"] and lines[-1],
                                    "selected Browser address", app)
                assert selected["box"][:2] == [2 * (area.x + 36), 2 * area.y] and selected["scale"] == 2, selected
                assert selected["thickness"] == 2 and selected["origin"] == 0, selected
                capture(f"selected-{name.split()[0].lower()}")
                replay(("k 106 1", "k 106 0"))  # Right collapses selection at the end.
                caret = wait_for(lambda: (lines := entries()) and lines[-1]["anchor"] == lines[-1]["caret"]
                                 and lines[-1]["caret"] == selected["caret"] and lines[-1], "repositioned caret", app)
                assert caret["digest"] == selected["digest"] and caret["thickness"] == 2, caret
                edits[name] = {"selected": selected, "caret": caret, "painted_caret": visible_caret(name.split()[0], caret)}
                replay(("k 1 1", "k 1 0"))
            click_control(address_name)
            type_text("fixture.example/" * 9)
            scrolling = wait_for(lambda: (lines := entries()) and lines[-1]["origin"] < -20 and lines[-1],
                                 "final-pixel address scroll", app)
            assert scrolling["origin"] + scrolling["caret"] == scrolling["box"][2] - scrolling["thickness"]
            capture("address-overflow")
            result = {"buffers": buffers, "labels": labels, "regions": regions, "scales": sorted(scales),
                      "edits": edits, "scrolling": scrolling, "window": bounds, "output": output}
            if reference:
                earlier = json.loads(reference.read_text())
                for key in ("labels", "edits", "scrolling"):
                    assert result[key] == earlier[key], (key, result[key], earlier[key])
                overlap = {}
                for name, region in regions.items():
                    icon = name in ("Home", "Close window")
                    options = dict(light_ink=theme != "daylight", coverage=0.35 if icon else 0.8,
                                   local_background=helper and not icon)
                    a, b = [foreground_samples(path, receipt["window"], receipt["output"], {name: region}, **options)[name]
                            for path, receipt in ((artifacts / "browser.png", result),
                                                  (reference.with_name("browser.png"), earlier))]
                    overlap[name] = sum(x & y for x, y in zip(a, b)) / sum(x | y for x, y in zip(a, b))
                result["painted_overlap"] = overlap
                assert min(overlap.values()) >= 0.90, overlap
            (artifacts / "result.json").write_text(json.dumps(result, indent=2) + "\n")
            return
        close = control_box("Close window")
        assert close.height == 40
        gpu_frame = None
        if helper:
            def presented_glass():
                log = (artifacts / "browser.log").read_text()
                glass = set(re.findall(r"^shell-profile glass frame=(\d+) ", log, re.M))
                frames = re.findall(r"^shell-profile presented frame=(\d+) ", log, re.M)
                return next((int(frame) for frame in frames if frame in glass), None)

            # The helper hello precedes CPU warm-up frames. Wait for a GPU frame
            # to be presented before comparing the inactive field pixel for pixel.
            gpu_frame = wait_for(presented_glass, "presented GPU Browser glass", app)
        start = capture("start-compact")
        top = click_control(address_name)
        center = control_box(address_name, lower=True)
        assert top.height == center.height == 40 and top.y < center.y
        type_text("fixture")
        def field_pixels(frame, box):
            w = rect(address_name)
            return frame.crop((w["x"] + box.x + 37, w["y"] + box.y + 8,
                               w["x"] + box.x + box.width - 44, w["y"] + box.y + 32)).tobytes()
        def typed_address():
            frame = capture("address")
            return frame if field_pixels(frame, top) != field_pixels(start, top) else None
        edited = wait_for(typed_address, "typed address visible in the toolbar field", app)
        assert field_pixels(edited, center) == field_pixels(start, center)
        replay(("k 1 1", "k 1 0"))  # Escape dismisses the toolbar edit.
        click_control(address_name, lower=True)
        type_text("middle")
        def center_address():
            frame = capture("address-center")
            return frame if (field_pixels(frame, center) != field_pixels(start, center) and
                             field_pixels(frame, top) == field_pixels(start, top)) else None
        wait_for(center_address, "typed address visible only in the Start page field", app)
        shortcut(4, KEYS["l"])
        shortcut(4, KEYS["a"])
        type_text(f"zhttp://127.0.0.1:{http.server_port}/")
        replay(("k 102 1", "k 102 0", "k 111 1", "k 111 0"))  # Home, Delete
        type_text("\n")
        address_height = top.height
        result["chrome"] = {"address_height_lp": address_height, "toolbar_correct": True,
                            "first_gpu_presentation": gpu_frame}
        if fullscreen:
            trace = artifacts / "browser.log"
            original = wait_for(window, "floating Browser", app)
            content = page_box(original["rect"])
            full_width, full_height = view_size
            assert window()["rect"] == original["rect"]

            def metrics(width, height, dom):
                last = http.views[-1] if http.views else {}
                return last if (last.get("width"), last.get("height"), last.get("fullscreen")) == (
                    [str(width)], [str(height)], [str(dom).lower()]) else None

            def full_view(dom, label):
                def committed():
                    state = window()
                    if not state or not state["fullscreen"]:
                        return None
                    if state["rect"] != {"x": 0, "y": 0, "width": full_width, "height": full_height}:
                        return None
                    return metrics(full_width, full_height, dom)
                state = wait_for(committed, label, app)
                capture(label)
                return state

            def exit_fullscreen(label):
                replay(("k 1 1", "k 1 0"))
                def restored():
                    state = window()
                    return state and not state["fullscreen"] and state["id"] == original["id"] and \
                        state["rect"] == original["rect"] and metrics(content["width"], content["height"], False)
                return wait_for(restored, label, app)

            wait_for(lambda: metrics(content["width"], content["height"], False) and
                     http.views[-1]["ready"] == ["4"], "real Chromium video document buffered", app)
            replay(("k 87 1", "k 87 0"))
            f11 = full_view(False, "fullscreen-f11")
            exit_fullscreen("Escape restored the F11 window")
            click_control("Menu")
            click_control("Full screen")
            menu = full_view(False, "fullscreen-menu")
            exit_fullscreen("Escape restored the menu window")

            click(content["x"] + 75, content["y"] + 72)
            wait_for(lambda: http.views and http.views[-1]["paused"] == ["false"], "video playing", app)
            click(content["x"] + 75, content["y"] + 120)
            dom = full_view(True, "fullscreen-dom")
            wait_for(lambda: "create_inhibitor(" in trace.read_text(), "desktop video inhibitor", app)

            def unlocked():
                command = subprocess.run([control, "focus-output", OUTPUT], env=env, timeout=3,
                                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                return command.returncode == 0

            start = time.monotonic()
            while time.monotonic() - start < 16.25:
                assert unlocked(), "the desktop locked while fullscreen video played"
                time.sleep(.25)
            played = time.monotonic() - start
            last = metrics(full_width, full_height, True)
            assert last and last["paused"] == ["false"] and float(last["time"][0]) >= 16, last
            frame = capture("fullscreen-playing")
            red, green, blue = frame.getpixel((full_width // 2, full_height // 2))
            assert blue > 225 and red < 30 and green < 30, (red, green, blue)
            restored = exit_fullscreen("Escape restored the DOM fullscreen window")
            http.pause_video = True
            wait_for(lambda: http.views[-1]["paused"] == ["true"] and http.views[-1]["ended"] == ["false"],
                     "Chromium paused before the clip ended", app)
            wait_for(lambda: re.search(r"zwp_idle_inhibitor_v1[#@]\d+\.destroy\(", trace.read_text()),
                     "desktop inhibitor released", app)
            released = time.monotonic()
            wait_for(lambda: not unlocked(), "locked after the desktop Chromium pause", app, timeout=11)
            result.update(f11=f11, menu=menu, dom=dom, restored=restored, last_playing=last,
                          played_without_input_s=played, lock_after_release_s=time.monotonic()-released)
            capture("fullscreen-video-locked")
            (artifacts / "fullscreen-receipt.json").write_text(json.dumps(result, indent=2) + "\n")
            print("PASS native desktop Chromium DOM fullscreen, F11, menu, Escape and video idle")
            return
        page_ready("compact", 540, 520, time.monotonic())
        identifier = str(window()["id"])
        began = time.monotonic()
        run(control, "window", identifier, "maximize")
        qhd = page_ready("qhd", 2560, 1440, began)
        assert qhd["width"] > 2300
        wide_address = control_box(address_name)
        assert wide_address.height == address_height and wide_address.x < 520
        page = capture("qhd-rounded")
        assert page.getpixel((qhd["x"], qhd["y"])) != WIDE
        assert page.getpixel((qhd["x"] + 12, qhd["y"] + 12)) == WIDE
        result["chrome"]["wide_toolbar_x_lp"] = wide_address.x
        shortcut(4, KEYS["t"])
        for name in ("YouTube", "Wikipedia", "GitHub", "Google"):
            assert control_box(name).width > 0
        assert control_box("Downloads").height == address_height
        assert control_box("Browser settings").x > 2100
        capture("start-qhd")
        shortcut(5, 15)  # Ctrl+Shift+Tab returns to the real page.
        page_ready("previous-tab", 2560, 1440, time.monotonic())
        shortcut(4, 15)  # Ctrl+Tab goes forward to Start.
        assert control_box("YouTube").height == 96
        shortcut(4, KEYS["w"])
        page_ready("qhd-tab-restored", 2560, 1440, time.monotonic())
        result["chrome"]["tab_navigation"] = True

        right_x = qhd["x"] + qhd["width"] - 96
        move(right_x, qhd["y"] + qhd["height"] // 2)
        pointer.send("scroll 280")
        wait_for(lambda: any(target == "/scroll" and float(query["y"][0]) > 0
                             for target, query in http.requests), "wheel on the right of QHD", app)
        click(right_x, qhd["y"] + qhd["height"] - 110)
        wait_for(lambda: ("/focus", {}) in http.requests, "focus at lower-right", app)
        type_text("QHD")
        wait_for(lambda: ("/input", {"value": ["QHD"]}) in http.requests, "text input at lower-right", app)
        capture("qhd-input")
        result["qhd"]["right_wheel_and_input"] = True

        if check_4k:
            began = time.monotonic()
            mode(3840, 2160)
            page_ready("4k", 3840, 2160, began)

        began = time.monotonic()
        run(control, "window", identifier, "maximize")
        restored = page_ready("restored", 540, 520, began)
        assert restored["width"] == result["compact"]["viewport"]["width"]
        click(restored["x"] + restored["width"] - 96, restored["y"] + restored["height"] - 40)
        wait_for(lambda: any(path == "/right" for path, _ in http.requests), "click at restored lower-right", app)
        def right_frame():
            frame = capture("right-link")
            pixel = frame.getpixel((restored["x"] + 320, restored["y"] + restored["height"] // 2))
            return frame if min(pixel) > 240 else None
        wait_for(right_frame, "linked Chromium page visible", app)
        result["restored"]["lower_right_link"] = True
        shortcut(8, 105)  # Alt+Left
        page_ready("history-restored", 540, 520, time.monotonic())
        shortcut(4, KEYS["t"])
        wait_for(lambda: next(controls("YouTube"), None), "native new-tab view", app)
        capture("new-tab")
        shortcut(4, KEYS["w"])
        page_ready("tab-restored", 540, 520, time.monotonic())
        click(restored["x"] + restored["width"] - 96, restored["y"] + restored["height"] - 180)
        download = Path(os.environ["HOME"]) / "Downloads" / "viewport-receipt.txt"
        wait_for(lambda: download.is_file() and download.read_bytes() == DOWNLOAD,
                 "browser download with exact output bytes", app)
        capture("download-complete")
        result["restored"]["history_tab_and_download"] = True

    if helper:
        assert "glass on the GPU" in (artifacts / "browser.log").read_text()
    result["chrome"]["gpu_material"] = helper
    (artifacts / "receipt.json").write_text(json.dumps(result, indent=2) + "\n")
    print("PASS native Browser chrome, tab navigation, rounded page and responsive Chromium CSS viewport")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--4k", dest="check_4k", action="store_true")
    parser.add_argument("--gpu", action="store_true", help="Use and verify the Shell glass GPU helper")
    parser.add_argument("--fullscreen-video", action="store_true", help="Check all fullscreen routes with decoded video")
    parser.add_argument("--tab-motion", action="store_true", help="Observe real Chromium tab switches")
    parser.add_argument("--reduced-tab-motion", action="store_true", help="Verify immediate tab switches in Reduced Motion")
    parser.add_argument("--density", action="store_true", help="Move the Browser across mixed-DPI outputs")
    parser.add_argument("--density-reference", type=Path, help="Compare uniform double scale to a mixed-DPI result.json")
    parser.add_argument("--theme", choices=("daylight", "graphite", "aurora", "amoled"), default="daylight")
    args = parser.parse_args()
    if args.reduced_tab_motion and not args.tab_motion:
        parser.error("--reduced-tab-motion requires --tab-motion")
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.check_4k, args.gpu,
             args.density or bool(args.density_reference), args.density_reference, args.theme, args.fullscreen_video,
             args.tab_motion, args.reduced_tab_motion)
