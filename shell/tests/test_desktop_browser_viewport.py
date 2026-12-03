#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive a real native Browser and WebKit CSS resize/interaction fixture."""
import argparse
from contextlib import ExitStack, closing
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import select
import subprocess
import threading
import time
from urllib.parse import parse_qs, urlsplit

from PIL import Image

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


OUTPUT = "HEADLESS-1"
APP_ID = "org.dodaskot.MainlineShell.Browser"
COMPACT = (24, 86, 134)
WIDE = (21, 128, 61)
DOWNLOAD = b"WebKit native viewport download fixture\n"
KEYS = {symbol: code for row, start in (("1234567890", 2), ("qwertyuiop", 16),
                                       ("asdfghjkl", 30), ("zxcvbnm", 44))
        for code, symbol in enumerate(row, start)}
KEYS.update({".": 52, "/": 53, ":": 39, "\n": 28})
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
        self.wfile.write(body)

    def log_message(self, *_):
        pass


def exercise(stage, artifacts, check_4k):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    settings.mkdir(parents=True, mode=0o700)
    (settings / "settings.json").write_text('{"theme":"daylight","language":0,"animation":5}')
    (settings.parent / "user-dirs.dirs").write_text('XDG_DOWNLOAD_DIR="$HOME/Downloads"\n')
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_GPU="0", MAINLINE_SHELL_PROFILE="1",
               WLR_HEADLESS_OUTPUTS="1", GDK_BACKEND="wayland", GTK_USE_PORTAL="0")
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus",
                    "--object-path", "/org/a11y/bus", "--method", "org.freedesktop.DBus.Properties.Set",
                    "org.a11y.Status", "IsEnabled", "<true>"], env=env, capture_output=True, check=True, timeout=4)
    Atspi.init()
    root = Atspi.get_desktop(0)
    result = {}
    with ExitStack() as stack:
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

        mode(*view_size)
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        app = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "browser"],
                                          dict(env, MAINLINE_SHELL_SIZE="540x520"), artifacts / "browser.log"))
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

        def move(x, y):
            pointer.send(f"move {x} {y} {view_size[0]} {view_size[1]}")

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

        def click_control(name):
            _, area = wait_for(lambda: min(((box.y, box) for box in controls(name)),
                                           key=lambda item: item[0], default=None), name, app)
            w = rect(name)
            click(w["x"] + area.x + area.width // 2, w["y"] + area.y + area.height // 2)
            return area.height

        def page_box(window_box):
            top = 152 if window_box["width"] < 660 else 104
            return {"x": window_box["x"] + 16, "y": window_box["y"] + top,
                    "width": window_box["width"] - 32, "height": window_box["height"] - top - 16}

        def capture(name):
            path = artifacts / (name + ".png")
            run("grim", "-l", "1", "-o", OUTPUT, path)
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
                wait_for(lambda: ("/viewport", expected) in http.requests, f"{label} real WebKit CSS viewport", app)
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
            wait_for(visible, f"{label} WebKit media-query repaint", app)
            result[label] = {"window": row["rect"], "viewport": box, "reported": expected,
                             "first_visible_ms": round((time.monotonic() - began) * 1000)}
            return box

        address_height = click_control("Search or type an address")
        assert address_height == 40
        type_text(f"http://127.0.0.1:{http.server_port}/")
        capture("address")
        type_text("\n")
        page_ready("compact", 540, 520, time.monotonic())
        identifier = str(window()["id"])
        began = time.monotonic()
        run(control, "window", identifier, "maximize")
        qhd = page_ready("qhd", 2560, 1440, began)
        assert qhd["width"] > 2300
        assert wait_for(lambda: next(controls("Search or type an address"), None),
                        "QHD address control", app).height == address_height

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
        wait_for(right_frame, "linked WebKit page visible", app)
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

    (artifacts / "receipt.json").write_text(json.dumps(result, indent=2) + "\n")
    print("PASS native WebKit CSS viewport, media queries, lower-right pointer and text input")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--4k", dest="check_4k", action="store_true")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.check_4k)
