#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the Applications page entered from the native desktop Home window."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import select
import subprocess
import time

from private_bus import start_private_test
from test_desktop_fractional_scale import committed_buffers, foreground_samples
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


OUTPUT = "HEADLESS-1"
MODES = {
    "qhd": ("2560x1440", "normal", "1", (2560, 1440)),
    "portrait-90": ("1920x1080", "90", "1.25", (864, 1536)),
    "portrait-270": ("1920x1080", "270", "1.5", (720, 1280)),
    "qhd-200": ("2560x1440", "normal", "2", (1280, 720)),
}
BUILTINS = ("Files", "Browser", "Terminal", "Player")
BUILTIN_ARTWORK = dict(zip(BUILTINS, ("files", "browser", "terminal", "play-outline")))


def exercise(stage, out, mode, measure_only, density=False, reference=None, gpu=False, theme="daylight",
             icon_motion=False):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    lib = stage / "lib/mainline-shell"
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if gpu else "0",
               WLR_HEADLESS_OUTPUTS="2" if density else "1", MAINLINE_SHELL_SIZE="680x620" if density else "520x440",
               GDK_BACKEND="wayland", LC_ALL="C.UTF-8", LANGUAGE="en",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", GTK_USE_PORTAL="0",
               PATH=f"{stage / 'bin'}:{os.environ['PATH']}")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    config = Path(env["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    settings = {"theme": theme, "language": 0, "effects": 2, "animation": 0 if icon_motion else 5}
    if density:
        settings["glass_motion"] = False
    (config / "settings.json").write_text(json.dumps(settings))
    cache = Path(env["XDG_CACHE_HOME"]) / "mainline-shell"
    cache.mkdir(parents=True)
    (cache / "system-updates.json").write_text(json.dumps({
        "state": "ready", "count": 7, "checked_at": int(time.time()),
    }))
    (config / "desktop.json").write_text('{"panel_defaults":{"height":38,"dock_mode":"always"}}')
    applications = Path(env["XDG_DATA_HOME"]) / "applications"
    applications.mkdir(parents=True)
    app_data = runtime / "empty-system-data"
    app_data.mkdir()
    launched = runtime / "launched"
    icon = runtime / "sample.svg"
    if density:
        icon.write_text('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64">'
                        '<path fill="#dc243a" d="M5 8h54v48H5z"/><path fill="#34d878" d="M16 48l19-30 13 30z"/></svg>')
    for i in range(32):
        command = f"/usr/bin/touch {launched}" if i == 0 else "/usr/bin/true"
        (applications / f"org.mainline.Sample{i:02}.desktop").write_text(
            f"[Desktop Entry]\nType=Application\nName=Sample application {i:02}\nExec={command}\n"
            + (f"Icon={icon}\n" if density and i == 0 else ""))
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    registry = Atspi.get_desktop(0)
    physical, transform, scale, size = MODES[mode]

    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                             env, out / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()),
                                                      None), "private Wayland", server)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=6)

        def state():
            return json.loads(run(lib / "mainline-desktop-control", "state"))

        def display():
            return next(entry for entry in state()["outputs"] if entry["name"] == OUTPUT)

        def workarea():
            rect = display()["rect"]
            return dict(rect, y=rect["y"] + 42, height=rect["height"] - 42)  # panel 38 + its 4 gap

        def window():
            return next((entry for entry in state()["windows"] if entry["app"] == "org.dodaskot.MainlineShell"
                         and entry["rect"]["width"]), None)

        if density:
            left_scale, left_width = ("2", 1280) if reference else ("1", 2560)
            run("wlr-randr", "--output", "HEADLESS-2", "--custom-mode", "2560x1440@60Hz",
                "--scale", left_scale, "--pos", "0,0", "--output", OUTPUT, "--custom-mode", "2560x1920@60Hz",
                "--transform", "90", "--scale", "2" if reference else "1.25", "--pos", f"{left_width},0")
            run(lib / "mainline-desktop-control", "focus-output", OUTPUT if reference else "HEADLESS-2")
        else:
            run("wlr-randr", "--output", OUTPUT, "--custom-mode", f"{physical}@60Hz", "--transform", transform,
                "--scale", scale, "--pos", "0,0")
        if not measure_only and not density:
            stack.enter_context(process([lib / "native-session-start"], env, out / "chrome.log"))
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"
        motion_log = out / "icon-motion.log"
        client = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "home"],
                                             dict(env, MAINLINE_SHELL_PROFILE="1", WAYLAND_DEBUG="client",
                                                  MAINLINE_MATERIAL_TRACE=str(out / "material.log"),
                                                  MAINLINE_ICON_MOTION_TRACE=str(motion_log) if icon_motion else "",
                                                  MAINLINE_MATERIAL_TEXT="ceramic" if gpu else "normal",
                                                  XDG_DATA_DIRS=str(app_data)),
                                             out / "home.log"))

        def children(node):
            node.clear_cache()
            return [child for index in range(node.get_child_count()) if (child := node.get_child_at_index(index))]

        def controls():
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                for app in children(registry):
                    if app.get_process_id() == client.pid:
                        return {node.get_name(): node for frame in children(app) for node in children(frame)}
            except GLib.Error:
                pass
            return {}

        def box(name):
            node = controls().get(name)
            if node:
                r = node.get_extents(Atspi.CoordType.WINDOW)
                if r.width > 0 and r.height > 0:
                    return r.x, r.y, r.width, r.height
            return None

        def geometry(names):
            return {name: wait_for(lambda: box(name), name, client) for name in names}

        def move(x, y):
            extent = size
            if density:
                outputs = [entry["rect"] for entry in state()["outputs"]]
                extent = (max(rect["x"] + rect["width"] for rect in outputs),
                          max(rect["y"] + rect["height"] for rect in outputs))
            pointer.send(f"move {x} {y} {extent[0]} {extent[1]}")

        def click(name):
            x, y, w, h = geometry((name,))[name]
            frame = window()["rect"]
            move(frame['x'] + x + w // 2, frame['y'] + y + h // 2)
            pointer.send("press")
            pointer.send("release")

        def key(code):
            for value in (1, 0):
                keyboard.stdin.write(f"k {code} {value}\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"

        phases = {}

        def capture(name, apps=BUILTINS):
            controls_geometry = geometry((*apps, "Search applications", "Close window"))
            phases[name] = {"window": window()["rect"], "controls": controls_geometry}
            run("grim", "-o", OUTPUT, out / f"{name}.png")

        def manage(action):
            run(lib / "mainline-desktop-control", "window", str(original["id"]), action)

        def wait_floating():
            try:
                wait_for(lambda: window()["rect"] == original["rect"] and box("Maximize"),
                         "original floating bounds", client)
            except RuntimeError as error:
                raise RuntimeError(f"{error}. Original {original}; latest {window()}; controls {list(controls())}") from error

        original = wait_for(window, "native floating Home", client)
        if density:
            def sample(output, percentage):
                def ready():
                    view = window()
                    if not view or view["output"] != output:
                        return None
                    trace = (out / "home.log").read_text()
                    frames = committed_buffers(trace)
                    if not frames or (gpu and ("glass on the GPU:" not in trace or len(frames) < 3)):
                        return None
                    frame = frames[-1]
                    expected = tuple((dimension * percentage + 50) // 100 for dimension in (680, 620))
                    return frame if frame["preferred_scale"] == percentage * 120 // 100 and frame["shm"] == expected else None
                return wait_for(ready, f"Home on {output}, {percentage}%", client)

            buffers = {}
            if not reference:
                buffers[100] = sample("HEADLESS-2", 100)
                run(lib / "mainline-desktop-control", "window", str(original["id"]), "move", OUTPUT)
                buffers[125] = sample(OUTPUT, 125)
                run("wlr-randr", "--output", OUTPUT, "--scale", "1.5")
                buffers[150] = sample(OUTPUT, 150)
                run("wlr-randr", "--output", OUTPUT, "--scale", "2")
            buffers[200] = sample(OUTPUT, 200)
            # Run both density profiles over the same part of the output. The
            # compositor can clamp the transferred window to an output edge.
            bounds = display()["rect"]
            target = (bounds["x"] + 140, bounds["y"] + 300)
            current = window()["rect"]
            if (current["x"], current["y"]) != target:
                wayland_log = out / "home.log"
                before = wayland_log.read_text().count(".move(wl_seat")
                move(current["x"] + 190, current["y"] + 20)
                pointer.send("press")
                wait_for(lambda: wayland_log.read_text().count(".move(wl_seat") > before, "Home move request", client)
                state()  # Round trip before motion, after the client requests the compositor grab.
                move(target[0] + 190, target[1] + 20)
                pointer.send("release")
                wait_for(lambda: (window()["rect"]["x"], window()["rect"]["y"]) == target,
                         "matching Home capture position", client)
            move(bounds["x"] + 80, bounds["y"] + 80)
            for app in (False, True):
                route = "apps" if app else "home"
                material_path = out / "material.log"
                route_trace_start = material_path.stat().st_size if app else 0
                if app:
                    click("Search applications")
                    wait_for(lambda: box("Back") and box("Sample application 00"), "the actual Applications catalog", client)
                phase_boxes = geometry((*BUILTINS, "Search applications", "Close window"))
                assert {phase_boxes[name][2:] for name in BUILTINS} == {(192, 128)}, phase_boxes
                assert all(phase_boxes[name][3] == 40 for name in ("Search applications", "Close window")), phase_boxes
                regions, expected_labels, expected_symbols = {}, {}, {}
                for name in (*BUILTINS, *(("Sample application 00",) if app else ())):
                    x, y, w, _ = geometry((name,))[name]
                    left, top = (12, 67) if app else (22, 58)
                    regions[name] = (2 * (x + left - 6), 2 * (y + top + 4), 2 * (x + w - left), 2 * (y + top + 44))
                    expected_labels[2 * (x + left), 2 * (y + top), 96] = name
                    left, top, icon_size = ((w - 36) // 2, 24, 36) if app else (22, 27, 24)
                    px, py, size_px = 2 * (x + left), 2 * (y + top), 2 * icon_size
                    regions[name + " icon"] = (px - 2, py - 2, px + size_px + 2, py + size_px + 2)
                    expected_symbols[px, py, size_px] = name
                x, y, _, h = phase_boxes["Search applications"]
                left = 40 if app else 42
                regions["Search applications"] = (2 * (x + left - 6), 2 * (y + 8), 2 * (x + 248), 2 * (y + h - 8))
                expected_labels[2 * (x + left), 2 * y, 2 * h] = "Search applications"
                shot = out / f"{route}.png"
                run("grim", "-l", "1", "-o", OUTPUT, shot)
                labels, symbols, scales = {}, {}, set()
                material_trace = material_path.read_bytes()
                for line in material_trace.decode().splitlines():
                    if line.startswith("home-foreground "):
                        _, x, y, w, h, factor, face, digest = line.split()
                        scales.add(float(factor))
                        name = expected_labels.get((int(x), int(y), int(h)))
                        if name and float(factor) == 2:
                            labels[name] = [int(w), face, digest]
                    elif line.startswith("home-symbol "):
                        _, x, y, px, glyph, kind = line.split()
                        name = expected_symbols.get(tuple(map(int, (x, y, px))))
                        if name:
                            symbols[name] = [glyph, kind]
                masked_sizes = {}
                if gpu:
                    assert "GPU helper failed" not in (out / "home.log").read_text()
                    for line in material_trace[route_trace_start:].decode().splitlines():
                        if line.endswith(" masked GG"):
                            glyph, w, h, _, _ = line.split()
                            assert w == h, line
                            masked_sizes.setdefault(glyph, set()).add(int(w))
                    for name, glyph in BUILTIN_ARTWORK.items():
                        # The exact startup symbols can precede the active GPU helper
                        # even when their reported output scale is already 200%.
                        if glyph in masked_sizes:
                            symbols[name] = [glyph, "masked"]
                assert set(labels) == set(expected_labels.values()), labels
                assert set(symbols) == set(expected_symbols.values()), symbols
                assert all(face == ("ceramic" if gpu else "normal") for _, face, _ in labels.values()), labels
                if app:
                    assert symbols["Sample application 00"] == ["app-icon", "xdg"], symbols
                assert all(symbols[name][1] in (("exact", "masked") if gpu else ("exact",)) for name in BUILTINS), symbols
                assert {phase / 100 for phase in buffers} <= scales, scales
                phases[route] = {
                    "window": window()["rect"], "output": display()["rect"], "regions": regions,
                    "labels": labels, "symbols": symbols, "controls": {name: list(box) for name, box in phase_boxes.items()},
                    "masked_sizes": {glyph: sorted(sizes) for glyph, sizes in masked_sizes.items()},
                }
                if app:
                    from PIL import Image
                    rect, display_rect = phases[route]["window"], phases[route]["output"]
                    left, top, right, bottom = regions["Sample application 00 icon"]
                    ox, oy = 2 * (rect["x"] - display_rect["x"]), 2 * (rect["y"] - display_rect["y"])
                    with Image.open(shot) as frame:
                        rgb = frame.crop((ox + left, oy + top, ox + right, oy + bottom)).convert("RGB").tobytes()
                    red = green = 0
                    for r, g, b in zip(rgb[0::3], rgb[1::3], rgb[2::3]):
                        red += r - g > 70 and r - b > 60
                        green += g - r > 65 and g - b > 45
                    assert min(red, green) > 100, (red, green)
                    phases[route]["xdg_pixels"] = {"red": red, "green": green}
            if reference:
                earlier = json.loads(reference.read_text())["phases"]
                for route, phase in phases.items():
                    for kind in ("labels", "symbols", "controls"):
                        assert phase[kind] == earlier[route][kind], (route, kind)
                    phase["painted_overlap"] = {}
                    for name in phase["regions"]:
                        icon_region = name.endswith(" icon")
                        options = dict(light_ink=theme != "daylight", coverage=0.35 if icon_region else 0.8,
                                       local_background=gpu and not icon_region)
                        pair = ((out / f"{route}.png", phase), (reference.with_name(f"{route}.png"), earlier[route]))
                        a, b = [foreground_samples(path, receipt["window"], receipt["output"],
                                                   {name: receipt["regions"][name]}, **options)[name]
                                for path, receipt in pair]
                        overlap = sum(x & y for x, y in zip(a, b)) / sum(x | y for x, y in zip(a, b))
                        phase["painted_overlap"][name] = overlap
            (out / "result.json").write_text(json.dumps({"buffers": buffers, "phases": phases}, indent=2) + "\n")
            if reference:
                for route, phase in phases.items():
                    for name, overlap in phase["painted_overlap"].items():
                        assert overlap >= 0.94, (route, name, overlap)
            return
        if not measure_only:
            # The dock and topbar map independently. A change in the initial
            # position only proves that one exclusive zone has taken effect.
            initial_size = original["rect"]["width"], original["rect"]["height"]
            manage("maximize")
            wait_for(lambda: window()["maximized"] and window()["rect"] == workarea() and box("Restore size"),
                     "Home in the fully reserved work area", client)
            manage("maximize")

            def floating_home():
                mapped = window()
                if not mapped:
                    return None
                rect = mapped["rect"]
                if not mapped["maximized"] and (rect["width"], rect["height"]) == initial_size and box("Maximize"):
                    return mapped
                return None

            original = wait_for(floating_home, "native floating Home with both panels mapped", client)
        if icon_motion:
            search = wait_for(lambda: controls().get("Search applications"), "Home search control", client)
            assert search.do_action(0)
            wait_for(lambda: box("Back") and box("Browser"), "Applications finished opening", client)
        else:
            click("Search applications")
        wait_for(lambda: (card := box("Files")) and card[1] < original["rect"]["height"] // 2,
                 "Applications inside Home", client)
        if not measure_only and not icon_motion:
            wait_for(lambda: box("Sample application 00"), "first indexed application", client)
        if icon_motion:
            from PIL import Image, ImageChops

            bounds = window()["rect"]
            x, y, width, _ = geometry(("Browser",))["Browser"]
            center = bounds["x"] + x + width // 2, bounds["y"] + y + 42
            crop = f"{center[0]-37},{center[1]-37} 74x74"
            samples = {}

            def sample(name):
                path = out / f"icon-{name}.png"
                run("grim", "-g", crop, path)
                with Image.open(path) as frame:
                    samples[name] = frame.convert("RGB")

            def poses():
                if not motion_log.exists():
                    return []
                return [(int(t), float(hover), float(press), int(px), int(py), int(edge))
                        for label, t, hover, press, px, py, edge in
                        (line.split() for line in motion_log.read_text().splitlines() if line.startswith("browser "))
                        if label == "browser"]

            away = bounds["x"] + 4, bounds["y"] + 60
            move(*away)
            time.sleep(.28)
            sample("rest")
            move(*center)
            sample("hover-entry")
            wait_for(lambda: any(hover > .98 and not contact for _, hover, contact, *_ in poses()),
                     "hover reaches the optical endpoint", client)
            sample("hover")
            pointer.send("press")
            sample("press-entry")
            wait_for(lambda: any(contact > .98 for _, _, contact, *_ in poses()),
                     "press reaches the optical endpoint", client)
            sample("pressed")
            previous = len(poses())
            move(*away)
            pointer.send("release")
            sample("release-entry")
            wait_for(lambda: any(not hover and not contact for _, hover, contact, *_ in poses()[previous:]),
                     "canceled press returns to optical rest", client)
            sample("released")
            observations = poses()
            assert sum(0 < hover < .98 for _, hover, _, *_ in observations) >= 3, observations
            assert sum(0 < press < .98 for _, _, press, *_ in observations[:previous]) >= 2, observations
            assert sum(0 < press < .98 for _, _, press, *_ in observations[previous:]) >= 2, observations
            for name in ("hover", "pressed"):
                assert ImageChops.difference(samples[name], samples["rest"]).getbbox(), name
            assert not ImageChops.difference(samples["released"],samples["rest"]).getbbox()
            assert box("Browser") and box("Search applications")
            (out / "icon-motion.json").write_text(json.dumps({"poses": observations, "output": display(),
                                                               "crop": crop, "canceled": True}, indent=2) + "\n")
            return
        capture("floating")
        manage("maximize")
        wait_for(lambda: window()["maximized"] and (measure_only or window()["rect"] == workarea()) and
                         box("Restore size"), "maximized Applications in work area", client)
        capture("maximized")
        if not measure_only:
            manage("fullscreen")
            wait_for(lambda: window()["fullscreen"] and window()["rect"] == display()["rect"], "true fullscreen", client)
            capture("fullscreen")
            manage("fullscreen")
            wait_for(lambda: window()["maximized"] and not window()["fullscreen"] and
                             window()["rect"] == workarea(), "fullscreen restores maximized work area", client)
        manage("maximize")
        wait_floating()
        if not measure_only:
            manage("snap-left")
            wait_for(lambda: window()["snap"] == "left", "snap to work area", client)
            capture("snapped")
            manage("unsnap")
            wait_floating()
            for code in (31, 30, 50, 25, 38, 18):  # sample
                key(code)
            wait_for(lambda: box("Sample application 00") and not box("Files"), "filtered real catalog", client)
            run("grim", "-o", OUTPUT, out / "filtered.png")
            key(109)  # Page Down
            wait_for(lambda: not box("Sample application 00"), "scroll more filtered rows", client)
            key(104)  # Page Up
            wait_for(lambda: box("Sample application 00"), "return to first filtered row", client)
            click("Clear")
            wait_for(lambda: box("Files"), "clear search", client)
            if mode == "qhd":
                frame = window()["rect"]
                x, y = frame["x"] + frame["width"] - 3, frame["y"] + frame["height"] - 3
                move(x, y)
                pointer.send("press")
                def resize_grab_active():
                    trace = (out / "home.log").read_text()
                    request = re.search(r"xdg_toplevel[#@]\d+\.resize\(", trace)
                    return request and re.search(r"xdg_toplevel[#@]\d+\.configure\(", trace[request.end():])

                wait_for(resize_grab_active, "compositor accepted CSD resize", client)
                for dx, dy, phase in ((62, 16, "resize-midpoint"), (154, 43, "resized")):
                    move(x + dx, y + dy)
                    wait_for(lambda: (rect := window()["rect"]) and
                             abs(rect["width"] - frame["width"] - dx) <= 1 and
                             abs(rect["height"] - frame["height"] - dy) <= 1, phase, client)
                    capture(phase)
                pointer.send("release")
            click("Back")
            wait_for(lambda: box("Edit favorites"), "Back to Home", client)
            click("Search applications")
            for code in (31, 30, 50, 25, 38, 18, 57, 11, 11):  # sample 00
                key(code)
            wait_for(lambda: box("Sample application 00") and not box("Files"), "filtered catalog before launch", client)
            click("Sample application 00")
            wait_for(launched.exists, "selected desktop entry actually launched", client)

    (out / "result.json").write_text(json.dumps({"mode": mode, "phases": phases}, indent=2) + "\n")
    if not measure_only:
        for phase in phases.values():
            boxes = phase["controls"]
            assert {boxes[name][2:] for name in BUILTINS} == {(192, 128)}, phase
            assert boxes["Search applications"][3] == boxes["Close window"][3] == 40, phase
        assert len({phases["floating"]["controls"][name][1] for name in BUILTINS}) > 1, phases
        assert len({phases["floating"]["controls"][name][0] for name in BUILTINS}) == 2, phases
        assert len({phases["maximized"]["controls"][name][0] for name in BUILTINS}) == 3, phases
        print(f"PASS {mode}: Applications geometry, grid reflow, search, scroll, Back and launch")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--mode", choices=MODES, default="qhd")
    parser.add_argument("--measure-only", action="store_true", help="Record the old route without fixed-size assertions")
    parser.add_argument("--density", action="store_true", help="Move Home across mixed-DPI outputs")
    parser.add_argument("--density-reference", type=Path, help="Compare at uniform double scale to a mixed-DPI result.json")
    parser.add_argument("--gpu", action="store_true")
    parser.add_argument("--icon-motion", action="store_true", help="Capture live Browser glyph hover, press and cancellation")
    parser.add_argument("--theme", choices=("daylight", "graphite", "aurora", "amoled"), default="daylight")
    args = parser.parse_args()
    if args.icon_motion and (not args.gpu or args.mode != "qhd" or args.measure_only or args.density or args.density_reference):
        parser.error("--icon-motion requires the native QHD Maximum test")
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.mode, args.measure_only,
             args.density or bool(args.density_reference), args.density_reference, args.gpu, args.theme, args.icon_motion)
