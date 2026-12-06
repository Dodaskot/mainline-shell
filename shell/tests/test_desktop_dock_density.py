#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the editor and actual dock layout on two private Wayland outputs."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import select
import subprocess
import sys
import time

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import wait_for


PRIMARY, PORTRAIT = "HEADLESS-2", "HEADLESS-1"
APP = {PRIMARY: "qa.dock-density.primary", PORTRAIT: "qa.dock-density.portrait"}
ITEMS = 7


def exercise(stage, out):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    settings.mkdir(parents=True, mode=0o700)
    (settings / "settings.json").write_text('{"theme":"graphite","language":0,"animation":"off"}')
    profile = settings / "desktop.json"
    profile.write_text('{"pins":[]}')
    lib = stage / "lib/mainline-shell"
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
        if parent is None:
            return
        try:
            parent.clear_cache()
            yield parent
            for index in range(parent.get_child_count()):
                yield from nodes(parent.get_child_at_index(index))
        except GLib.Error:
            return

    def find(name, role, parent=root, visible=True):
        while GLib.MainContext.default().iteration(False):
            pass
        for node in nodes(parent):
            try:
                if node.get_name() == name and node.get_role() == role and (not visible or
                        node.get_state_set().contains(Atspi.StateType.SHOWING)):
                    return node
            except GLib.Error:
                continue
        return None

    def dimensions(node):
        rect = node.get_extents(Atspi.CoordType.WINDOW)
        return [rect.x, rect.y, rect.width, rect.height]

    def overview_bounds(item):
        # Updates has its own icon, next to the captioned window overview.
        dock_window = item.get_parent()
        while dock_window and dock_window.get_role() not in (Atspi.Role.FRAME, Atspi.Role.WINDOW):
            dock_window = dock_window.get_parent()
        if not dock_window:
            return None
        updates = find("Updates", Atspi.Role.PUSH_BUTTON, dock_window)
        overview = find("Windows (Super+Tab)", Atspi.Role.PUSH_BUTTON, dock_window)
        if not updates or not overview or find("All displays", Atspi.Role.TOGGLE_BUTTON, dock_window):
            return None
        button = dimensions(overview)
        update = dimensions(updates)
        if button[2] >= 44 and button[3] >= 40 and update[2] >= 32 and update[3] >= 40 and update[0] + update[2] <= button[0]:
            return button
        return None

    def dock_frames(name):
        app = find(f"Mainline Shell panel — {name}", Atspi.Role.APPLICATION, visible=False)
        return [node for node in nodes(app) if node.get_role() == Atspi.Role.FRAME and node.get_name() == "Dock"]

    def collapsed(name):
        try:
            frames = dock_frames(name)
            return len(frames) == 1 and find("Open dock", Atspi.Role.PUSH_BUTTON, frames[0]) is not None
        except GLib.Error:
            return False

    def dock(name):
        try:
            scroll = next((frame for frame in dock_frames(name) if find("Windows (Super+Tab)", Atspi.Role.PUSH_BUTTON, frame)), None)
            if not scroll:
                return None
            assert not find("Search apps (Super+Space)", Atspi.Role.PUSH_BUTTON, scroll)
            previous = find("Previous dock items", Atspi.Role.PUSH_BUTTON, scroll)
            following = find("More dock items", Atspi.Role.PUSH_BUTTON, scroll)
            right_node = following or find("Updates", Atspi.Role.PUSH_BUTTON, scroll)
            if not right_node:
                return None  # The layer can disappear between AT-SPI requests.
            start = 6
            if previous:
                left = dimensions(previous)
                start = left[0] + left[2]
            right = dimensions(right_node)
            viewport = [start, 0, right[0] - start, dimensions(scroll)[3]]
            buttons = [node for node in nodes(scroll) if node.get_role() == Atspi.Role.PUSH_BUTTON and node.get_name().startswith(APP[name] + ".")]
            if not buttons:
                return None
            item = buttons[0]
            items = [dimensions(button) for button in buttons]
            overview = overview_bounds(item)
        except GLib.Error:
            return None
        if not all(item[2] > 4 and item[3] > 4 for item in items):
            return None
        full = sum(item[0] >= viewport[0] and item[0] + item[2] <= viewport[0] + viewport[2] for item in items)
        return {"item_widths": sorted({item[2] for item in items}), "item_heights": sorted({item[3] for item in items}),
                "viewport": viewport, "fully_visible": full, "buttons": items, "overview": overview}

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, out / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland socket", compositor)
        os.environ["WAYLAND_DISPLAY"] = env["WAYLAND_DISPLAY"]

        def run(*args):
            return subprocess.check_output(args, env=env, timeout=4)

        def control(*args):
            return run(lib / "mainline-desktop-control", *args)

        def state():
            return json.loads(control("state"))

        run("wlr-randr", "--output", PRIMARY, "--custom-mode", "752x1280@60Hz", "--pos", "0,0",
            "--output", PORTRAIT, "--custom-mode", "2560x1504@60Hz", "--scale", "2", "--transform", "90",
            "--pos", "752,0")
        chrome = stack.enter_context(process([sys.executable, "-B", lib / "desktop_chrome.py"], env, out / "desktop.log"))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"
        for display in (PRIMARY, PORTRAIT):
            control("focus-output", display)
            for index in range(ITEMS):
                app = f"{APP[display]}.{index}"
                stack.enter_context(process(["foot", "-o", "main.initial-window-size-pixels=420x220",
                                              "--title", app, "-a", app, "sleep", "180"], env, out / (app + ".log")))
            wait_for(lambda: sum(window["output"] == display for window in state()["windows"]) == ITEMS,
                     f"{ITEMS} real Foot clients on {display}", compositor)

        def key(code, mods=0):
            for token in (f"m {mods} 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(token + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"

        def button(name):
            return find(name, Atspi.Role.PUSH_BUTTON)
        def scroll_to(name):
            for direction in (109, 104):  # Page Down / Page Up in the editor
                if target := button(name):
                    return target
                key(direction)
                time.sleep(.2)
                if target := button(name):
                    return target
            return wait_for(lambda: button(name), name, chrome)
        def choose(name, selection):
            target = selection
            for _ in range(4):
                widget = scroll_to(name)
                initial = widget.get_description()
                if initial == target:
                    return
                assert widget.get_action_iface().do_action(0), name
                wait_for(lambda: (node := button(name)) and node.get_description() != initial,
                         f"{name} changes from {initial}", chrome)
            assert scroll_to(name).get_description() == target, selection
        def click(name):
            assert scroll_to(name).get_action_iface().do_action(0), name
        def edit(output):
            control("focus-output", output)
            key(51, 64)
            wait_for(lambda: button("Panel"), "Configure panel", chrome)
            click("Panel")
            wait_for(lambda: button("Density"), "Panel settings", chrome)
        def editor_close():
            key(1)
            wait_for(lambda: not find("Configure panel", Atspi.Role.FRAME), "panel editor closes", chrome)

        def expect_width(output, width):
            return wait_for(lambda: value if (value := dock(output)) and value["item_widths"] == [width] else None,
                            f"{output} actual dock buttons are {width} logical pixels wide", chrome,
                            timeout=4)

        def expect_overview(output):
            wait_for(lambda: (value := dock(output)) and value["overview"],
                     f"{output} dock keeps separate Updates and captioned overview buttons", chrome, timeout=4)

        def window(identity):
            return next((entry for entry in state()["windows"] if entry["id"] == identity), {})

        def maximize(output):
            client = next(entry for entry in state()["windows"] if entry["output"] == output)
            control("window", str(client["id"]), "focus")
            control("window", str(client["id"]), "maximize")
            return wait_for(lambda: current if (current := window(client["id"])).get("maximized")
                            and current["rect"]["width"] >= 750 else None, "client fills work area", compositor)

        report = {}

        def capture(label, displays):
            report[label] = {display: dock(display) for display in displays}
            (out / "layout.json").write_text(json.dumps(report, indent=2) + "\n")
            for display in displays:
                run("grim", "-o", display, out / f"{label}-{display}.png")

        for display in (PRIMARY, PORTRAIT):
            expect_width(display, 64)
            expect_overview(display)
        main_window = maximize(PRIMARY)
        capture("01-regular", (PRIMARY, PORTRAIT))
        edit(PRIMARY)
        choose("Density", "Compact")
        try:
            expect_width(PRIMARY, 48)
        finally:
            capture("02-compact-preview", (PRIMARY, PORTRAIT))
        expect_width(PORTRAIT, 64)
        regular = report["01-regular"][PRIMARY]
        compact = report["02-compact-preview"][PRIMARY]
        # A clipped item at either edge can make the whole visible counts
        # equal. Measure the viewport available per item as well.
        assert compact["fully_visible"] >= regular["fully_visible"]
        compact_capacity = compact["viewport"][2] / compact["item_widths"][0]
        regular_capacity = regular["viewport"][2] / regular["item_widths"][0]
        assert compact_capacity > regular_capacity
        assert window(main_window["id"])["rect"] == main_window["rect"]
        assert not json.loads(profile.read_text()).get("panels")
        editor_close()
        expect_width(PRIMARY, 64)

        edit(PRIMARY)
        choose("Density", "Large")
        expect_width(PRIMARY, 72)
        click("Apply")
        wait_for(lambda: bool(json.loads(profile.read_text()).get("panels")), "local density saved", chrome)
        expect_width(PORTRAIT, 64)
        capture("03-large-applied", (PRIMARY, PORTRAIT))
        # Rounding to whole visible buttons can yield the same count at two densities.
        assert report["03-large-applied"][PRIMARY]["fully_visible"] <= report["01-regular"][PRIMARY]["fully_visible"]
        assert window(main_window["id"])["rect"] == main_window["rect"]
        click("Undo")
        expect_width(PRIMARY, 64)
        choose("Density", "Compact")
        choose("Bottom dock", "Always")
        click("Apply")
        expect_width(PRIMARY, 48)
        editor_close()
        expect_width(PRIMARY, 48)

        edit(PORTRAIT)
        choose("Density", "Large")
        expect_width(PORTRAIT, 72)
        choose("Bottom dock", "Show on gesture or click")
        click("Apply")
        editor_close()
        wait_for(lambda: collapsed(PORTRAIT), "portrait dock collapsed", chrome)
        maximized = maximize(PORTRAIT)
        key(32, 64)  # Super+D reveals the gesture dock.
        large = expect_width(PORTRAIT, 72)
        small = expect_width(PRIMARY, 48)
        expect_overview(PORTRAIT)
        assert small["item_heights"] == large["item_heights"] == [56]
        assert max(large["item_widths"]) < large["viewport"][2], large
        capture("04-independent-fixed-and-gesture", (PRIMARY, PORTRAIT))
        assert window(maximized["id"])["rect"] == maximized["rect"]

        def focused_dock_item():
            for node in nodes(root):
                try:
                    name = node.get_name()
                    if ((name.startswith(APP[PORTRAIT] + ".") or name in ("Home", "Apps"))
                            and node.get_state_set().contains(Atspi.StateType.FOCUSED)):
                        return node
                except GLib.Error:
                    continue
            return None

        for _ in range(10):
            if focused_dock_item():
                break
            key(15)
        visited = set()
        for _ in range(ITEMS + 2):
            active = wait_for(focused_dock_item, "keyboard focus reaches a portrait dock item", chrome)
            previous = active.get_name()
            visited.add(previous)
            key(106)
            wait_for(lambda: (node := focused_dock_item()) and node.get_name() != previous, "Right changes dock focus", chrome)
        assert visited == {"Home", "Apps", *(f"{APP[PORTRAIT]}.{index}" for index in range(ITEMS))}, visited
        active = wait_for(focused_dock_item, "keyboard focus remains in portrait dock overflow", chrome)
        active_bounds = dimensions(active)
        viewport = dock(PORTRAIT)["viewport"]
        assert viewport[0] <= active_bounds[0] and active_bounds[0] + active_bounds[2] <= viewport[0] + viewport[2]
        capture("05-portrait-overflow-focus", (PORTRAIT,))
        key(1)
        wait_for(lambda: collapsed(PORTRAIT) and window(maximized["id"])["focused"],
                 "Escape restores the portrait client", chrome)
        settings_saved = json.loads(profile.read_text())
        assert {(item["density"], item["dock_mode"]) for item in settings_saved["panels"].values()} == {
            ("compact", "always"), ("large", "gesture")}
        (out / "saved-profile.json").write_text(json.dumps(settings_saved, indent=2) + "\n")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    evidence = args.artifacts.resolve()
    evidence.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), evidence)
