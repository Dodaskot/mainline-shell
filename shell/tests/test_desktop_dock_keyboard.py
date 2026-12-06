#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Reach the permanent dock and its offscreen clients by keyboard in Wayland."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import select
import subprocess
import sys
import time

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import ROOT, VirtualPointer, wait_for


APP = "mainline.test.dock-keyboard"


def exercise(stage, out):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    settings.mkdir(parents=True, mode=0o700)
    (settings / "settings.json").write_text('{"theme":"graphite","language":0,"animation":"off"}')
    (settings / "desktop.json").write_text('{"panel_defaults":{"dock_mode":"always"}}')
    lib = stage / "lib/mainline-shell" if stage else ROOT / "compositor"
    chrome = lib / "desktop_chrome.py" if stage else ROOT / "shell/session/desktop_chrome.py"
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
               WLR_HEADLESS_OUTPUTS="2", GDK_BACKEND="wayland", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    root = Atspi.get_desktop(0)

    def nodes(parent):
        try:
            parent.clear_cache()
            yield parent
            for index in range(parent.get_child_count()):
                child = parent.get_child_at_index(index)
                if child:
                    yield from nodes(child)
        except GLib.Error:
            return

    def focused():
        while GLib.MainContext.default().iteration(False):
            pass
        for node in nodes(root):
            try:
                if node.get_state_set().contains(Atspi.StateType.FOCUSED):
                    yield node
            except GLib.Error:
                continue

    def focus_nodes():
        return [(node.get_name(), node.get_role_name()) for node in focused()]

    def dock_has_focus():
        return any(node.get_role() == Atspi.Role.PUSH_BUTTON and node.get_parent().get_name() == "Dock"
                   for node in focused())

    def tooltip_visible():
        return any(node.get_name() == "Dock tooltip" and node.get_state_set().contains(Atspi.StateType.SHOWING)
                   for node in nodes(root))

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, out / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland socket", compositor)
        os.environ["WAYLAND_DISPLAY"] = env["WAYLAND_DISPLAY"]
        port, neighbor = "HEADLESS-2", "HEADLESS-1"

        def run(*args):
            return subprocess.check_output(args, env=env, timeout=4)

        def control(*args):
            return run(lib / "mainline-desktop-control", *args)

        def state():
            return json.loads(control("state"))

        def shot(name, output=port):
            path = out / (name + ".png")
            run("grim", "-o", output, path)
            with Image.open(path) as image:
                return image.convert("RGB")

        run("wlr-randr", "--output", port, "--custom-mode", "2560x1440@60Hz", "--scale", "2", "--transform", "90",
            "--pos", "0,0", "--output", neighbor, "--custom-mode", "1280x800@60Hz", "--pos", "720,0")
        control("focus-output", port)
        desktop = stack.enter_context(process([sys.executable, "-B", chrome], env, out / "desktop.log"))
        for index in range(8):
            app = f"{APP}.{index}"
            stack.enter_context(process(["foot", "-o", "main.initial-window-size-pixels=420x220",
                                          "--title", f"Dock QA {index}", "--app-id", app, "/usr/bin/sleep", "240"],
                                         dict(env, WAYLAND_DEBUG="client"), out / (app + ".log")))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ready"
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def key(code, mods=0):
            for command in (f"m {mods} 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ok"

        def verify_app_key(app, code):
            trace = out / (app + ".log")
            delivered = re.compile(rf"wl_keyboard[@#]\d+\.key\(\d+, \d+, {code}, 1\)")
            old_length = len(trace.read_text())
            key(code)
            wait_for(lambda: delivered.search(trace.read_text()[old_length:]), f"client received key {code}", compositor)

        def dock_area(image):
            return image.crop((0, image.height - 65, image.width, image.height))

        wait_for(lambda: len(state()["windows"]) == 8, "eight real dock clients", compositor)
        wait_for(lambda: sum(node.get_name() == "Windows (Super+Tab)" for node in nodes(root)) == 2,
                 "permanent dock on both outputs", desktop)
        prior = next(window for window in state()["windows"] if window["focused"])
        assert prior["output"] == port, prior
        pointer.send("move 820 290 2000 1280")
        before = shot("01-portrait-before")
        adjacent = shot("01b-neighbor-before", neighbor)
        key(32, 64)  # Super+D, default native dock shortcut.
        try:
            wait_for(dock_has_focus, "Super+D focuses the permanent dock", desktop, timeout=3)
        except RuntimeError:
            pass  # Keep the actual alternate keyboard target in the negative-control receipt.
        active = focus_nodes()
        shot("02-portrait-after-shortcut")
        shot("02b-neighbor-after-shortcut", neighbor)
        (out / "shortcut.json").write_text(json.dumps({"focus": active, "prior": prior}, indent=2) + "\n")
        assert dock_has_focus(), active
        wait_for(tooltip_visible, "a keyboard-focused dock item shows its tooltip", desktop)
        shot("02c-portrait-dock-tooltip")
        assert next(window for window in state()["windows"] if window["id"] == prior["id"])["rect"] == prior["rect"]

        def focused_app():
            return next((name for name, _ in focus_nodes() if name.startswith(APP)), None)

        for _ in range(14):
            if focused_app():
                break
            key(15)  # Tab through controls from Home into app items.
            time.sleep(.08)
        assert focused_app(), focus_nodes()
        visited = []
        for _ in range(16):
            app = focused_app()
            if app and app not in visited:
                visited.append(app)
            if len(visited) == 8:
                break
            key(106)  # Right traverses the actual overflow; focus changes scroll the dock.
            time.sleep(.08)
        assert len(visited) == 8, visited
        assert focused_app() != prior["app"] or visited[0] != prior["app"]
        if focused_app() == prior["app"]:
            key(105)
        target = focused_app()
        assert target and target != prior["app"], (target, prior)
        node = next(node for node in focused() if node.get_name() == target)
        viewport = node.get_parent()
        while viewport and viewport.get_role() != Atspi.Role.FRAME:
            viewport = viewport.get_parent()
        assert viewport is not None, target
        item = node.get_extents(Atspi.CoordType.WINDOW)
        controls = {button.get_name(): button for button in nodes(viewport)}
        before_cue = controls["Previous dock items"].get_extents(Atspi.CoordType.WINDOW)
        after_cue = controls["More dock items"].get_extents(Atspi.CoordType.WINDOW)
        assert before_cue.x + before_cue.width <= item.x and item.x + item.width <= after_cue.x, (target, item, before_cue, after_cue)
        area = viewport.get_extents(Atspi.CoordType.WINDOW)
        assert area.x <= item.x and item.x + item.width <= area.x + area.width, (target, item, area)
        overflow = shot("03-portrait-overflow-focus")
        assert ImageChops.difference(dock_area(before), dock_area(overflow)).getbbox()
        key(28)  # Enter activates the focused client.
        wait_for(lambda: any(window["app"] == target and window["focused"] for window in state()["windows"]),
                 "keyboard activation of the dock client", compositor)
        key(32, 64)
        wait_for(dock_has_focus, "dock reachable again", desktop)
        key(1)
        wait_for(lambda: not focus_nodes(), "Escape returns keyboard from dock", desktop)
        wait_for(lambda: not tooltip_visible(), "closing the keyboard dock dismisses its tooltip", desktop)
        verify_app_key(target, 30)
        key(32, 64)
        wait_for(dock_has_focus, "dock focused for outside click", desktop)
        pointer.send("move 25 300 2000 1280")
        pointer.send("press")
        pointer.send("release")
        wait_for(lambda: not focus_nodes(), "outside click dismisses keyboard dock", desktop)
        verify_app_key(target, 32)

        chosen = next(window for window in state()["windows"] if window["app"] == target and window["focused"])
        control("window", str(chosen["id"]), "fullscreen")

        def window_fullscreen():
            return any(window["id"] == chosen["id"] and window["fullscreen"] for window in state()["windows"])

        wait_for(window_fullscreen, "local fullscreen window", compositor)
        time.sleep(.2)
        full = shot("04-fullscreen")
        key(32, 64)
        def launcher_focus():
            for node in focused():
                if node.get_name() == "Search apps and actions" and node.get_role() in (Atspi.Role.ENTRY, Atspi.Role.TEXT):
                    return True
            return False
        try:
            wait_for(launcher_focus, "launcher fallback above local fullscreen", desktop)
        except RuntimeError:
            (out / "fullscreen-focus.json").write_text(json.dumps(focus_nodes(), indent=2))
            raise
        fullscreen_launcher = shot("05-fullscreen-with-launcher")
        assert ImageChops.difference(full, fullscreen_launcher).getbbox()
        key(1)
        wait_for(lambda: not focus_nodes(), "fullscreen launcher releases keyboard focus", desktop)
        verify_app_key(target, 31)
        assert window_fullscreen()
        def fullscreen_repainted():
            # Exclusive keyboard focus is released at the start of the fade. Compare
            # the final scanout after the closing popup's pixels have left the output.
            return not ImageChops.difference(dock_area(full), dock_area(shot("06-fullscreen-after-launcher"))).getbbox()

        wait_for(fullscreen_repainted, "restored fullscreen pixels after the launcher fade", desktop)
        neighbor_after = shot("06b-neighbor-after", neighbor)
        neighbor_delta = ImageChops.difference(dock_area(adjacent), dock_area(neighbor_after))
        assert all(high <= 1 for _, high in neighbor_delta.getextrema()), neighbor_delta.getbbox()
        (out / "result.json").write_text(json.dumps({"classes": "private native Wayland, real Foot clients",
              "portrait": port, "neighbor": neighbor, "visited": visited, "activated": target,
              "keyboard_input_restored": True, "keyboard_tooltip": True,
              "fullscreen_launcher_preserved": True}, indent=2) + "\n")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path)
    parser.add_argument("--artifacts", required=True, type=Path)
    args = parser.parse_args()
    artifacts = args.artifacts.resolve()
    artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve() if args.stage else None, artifacts)
