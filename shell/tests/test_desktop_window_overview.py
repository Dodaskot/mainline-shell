#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive a real SSD window through the GTK overview's keyboard and AT-SPI actions."""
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
from test_sway_session import ROOT, wait_for


TITLE = "Foot Overview Controls"
APP = "mainline.test.overview-ssd"


def exercise(artifacts, stage):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell" if stage else ROOT / "compositor"
    chrome = lib / "desktop_chrome.py" if stage else ROOT / "shell/session/desktop_chrome.py"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    settings.mkdir(parents=True)
    (settings / "settings.json").write_text('{"theme":"graphite","language":0,"animation":"off"}')
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
               WLR_HEADLESS_OUTPUTS="1", GDK_BACKEND="wayland", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    root = Atspi.get_desktop(0)
    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                              env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland socket", server)
        desktop = stack.enter_context(process([sys.executable, "-B", chrome], env, artifacts / "desktop.log"))
        foot_trace = artifacts / "foot.log"
        stack.enter_context(process(["foot", "-o", "csd.preferred=server", "--title", TITLE, "--app-id", APP,
                                     "/usr/bin/sleep", "300"], dict(env, WAYLAND_DEBUG="client"), foot_trace))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ready"

        def item(name, focused=False):
            while GLib.MainContext.default().iteration(False):
                pass

            def visit(node):
                try:
                    node.clear_cache()
                    if node.get_name() == name and (not focused or node.get_state_set().contains(Atspi.StateType.FOCUSED)):
                        return node
                    for i in range(node.get_child_count()):
                        child = node.get_child_at_index(i)
                        if child and (match := visit(child)):
                            return match
                except GLib.Error:
                    return None

            root.clear_cache()
            for i in range(root.get_child_count()):
                app = root.get_child_at_index(i)
                if app and (match := visit(app)):
                    return match

        def window():
            state = json.loads(subprocess.check_output([lib / "mainline-desktop-control", "state"], env=env, timeout=3))
            return next((entry for entry in state["windows"] if entry["app"] == APP), None)

        def key(code, mods=0):
            for command in (f"m {mods} 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ok"

        def has_focus(name):
            return item(name, focused=True)

        def tab_to(name, mods=0):
            for _ in range(14):
                if has_focus(name):
                    return
                key(15, mods)
                time.sleep(.045)
            raise AssertionError(f"Tab didn't focus {name}")

        def activate(name):
            widget = wait_for(lambda: item(name), name, server)
            assert widget.get_role() == Atspi.Role.PUSH_BUTTON
            actions = widget.get_action_iface()
            assert actions and actions.get_n_actions() and actions.do_action(0), name

        def capture(name):
            subprocess.run(["grim", artifacts / f"{name}.png"], env=env, check=True, timeout=4)

        wait_for(window, TITLE, server)
        wait_for(lambda: root.get_child_count(), "desktop accessibility registration", desktop)
        assert ".configure(2)" in "".join(line for line in foot_trace.read_text().splitlines()
                                         if "zxdg_toplevel_decoration_v1" in line)

        def overview():
            key(15, 64)  # Super+Tab
            wait_for(lambda: item("Window overview"), "overview accessible frame", desktop)
            wait_for(lambda: has_focus("All displays"), "overview initial keyboard focus", desktop)

        overview()
        maximize = f"Maximize {TITLE}"
        resize = f"Restore size of {TITLE}"
        restore = f"Restore {TITLE}"
        minimize = f"Minimize {TITLE}"
        close = f"Close {TITLE}"
        tab_to(maximize)
        capture("overview-keyboard-focus")
        key(57)  # Space activates the focused GTK button.
        wait_for(lambda: window()["maximized"] and has_focus(resize), "maximize and preserved focus", desktop)
        capture("overview-maximized")
        activate(resize)
        wait_for(lambda: not window()["maximized"] and has_focus(maximize), "restore size via AT-SPI", desktop)
        tab_to(minimize, mods=1)  # Shift+Tab
        key(28)
        wait_for(lambda: window()["hidden"] and has_focus(restore), "minimize and focus the restore action", desktop)
        capture("overview-minimized")
        key(28)
        wait_for(lambda: window()["focused"] and not window()["hidden"] and not item(restore),
                 "restore and transfer keyboard focus to the application", desktop)
        overview()
        tab_to(close)
        activate(close)
        wait_for(lambda: not window() and has_focus("All displays"),
                 "close the actual window and keep overview keyboard focus", desktop)
        print("PASS real SSD window maximize, restore size, minimize, activate and close via GTK overview keyboard and AT-SPI")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.artifacts.resolve(), args.stage.resolve() if args.stage else None)
