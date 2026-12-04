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

from private_bus import start_private_test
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


def exercise(stage, out, mode, measure_only):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    lib = stage / "lib/mainline-shell"
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_GPU="0", WLR_HEADLESS_OUTPUTS="1",
               MAINLINE_SHELL_SIZE="520x440", GDK_BACKEND="wayland", LC_ALL="C.UTF-8", LANGUAGE="en",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", GTK_USE_PORTAL="0",
               PATH=f"{stage / 'bin'}:{os.environ['PATH']}")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    config = Path(env["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    (config / "settings.json").write_text('{"theme":"daylight","language":0,"effects":2,"animation":5}')
    (config / "desktop.json").write_text('{"panel_defaults":{"height":38,"dock_mode":"always"}}')
    applications = Path(env["XDG_DATA_HOME"]) / "applications"
    applications.mkdir(parents=True)
    app_data = runtime / "empty-system-data"
    app_data.mkdir()
    launched = runtime / "launched"
    for i in range(32):
        command = f"/usr/bin/touch {launched}" if i == 0 else "/usr/bin/true"
        (applications / f"org.mainline.Sample{i:02}.desktop").write_text(
            f"[Desktop Entry]\nType=Application\nName=Sample application {i:02}\nExec={command}\n")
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
            return dict(rect, y=rect["y"] + 42, height=rect["height"] - 42 - 94)  # panel 38 + its 4 gap

        def window():
            return next((entry for entry in state()["windows"] if entry["app"] == "org.dodaskot.MainlineShell"
                         and entry["rect"]["width"]), None)

        run("wlr-randr", "--output", OUTPUT, "--custom-mode", f"{physical}@60Hz", "--transform", transform,
            "--scale", scale, "--pos", "0,0")
        if not measure_only:
            stack.enter_context(process([lib / "native-session-start"], env, out / "chrome.log"))
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"
        client = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "home"],
                                             dict(env, MAINLINE_SHELL_PROFILE="1", WAYLAND_DEBUG="client",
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
            pointer.send(f"move {x} {y} {size[0]} {size[1]}")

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
        click("Search applications")
        wait_for(lambda: (card := box("Files")) and card[1] < original["rect"]["height"] // 2,
                 "Applications inside Home", client)
        if not measure_only:
            wait_for(lambda: box("Sample application 00"), "first indexed application", client)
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
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.mode, args.measure_only)
