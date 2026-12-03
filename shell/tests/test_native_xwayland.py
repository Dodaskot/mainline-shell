#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Qualify authenticated legacy windows in the Mainline compositor."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import select
import stat
import subprocess
import sys

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import wait_for


LEFT, RIGHT = "HEADLESS-1", "HEADLESS-2"
X11 = "Legacy X11 editor"
WAYLAND = "Native Wayland editor"
X_TEXT = "Текст із X11"
WL_TEXT = "Текст із Wayland"


def editor(title, path, text):
    import gi
    gi.require_version("Gtk", "3.0")
    gi.require_version("Gdk", "3.0")
    from gi.repository import Gdk, Gtk

    window = Gtk.Window(title=title)
    window.set_default_size(360, 240)
    content = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=14, margin=18)
    field = Gtk.Entry()
    content.add(Gtk.Label(label=title))
    content.add(field)
    window.add(content)
    menu = Gtk.Menu()
    menu.attach_to_widget(field, None)
    menu.add(Gtk.MenuItem(label="Legacy menu action"))
    menu.show_all()

    def report(line):
        with Path(path).open("a") as log:
            print(line, file=log)

    def key(_window, event):
        clipboard = Gtk.Clipboard.get(Gdk.SELECTION_CLIPBOARD)
        if event.keyval == Gdk.KEY_F8:
            menu.popup_at_widget(field, Gdk.Gravity.SOUTH_WEST, Gdk.Gravity.NORTH_WEST, event)
            report("popup")
            return True
        if event.keyval == Gdk.KEY_F9:
            window.fullscreen()
            return True
        if event.keyval == Gdk.KEY_F6:
            clipboard.set_text(text, -1)
            report("copy")
            return True
        if event.keyval == Gdk.KEY_F7:
            clipboard.request_text(lambda _clipboard, value, _: report(f"paste:{value}"), None)
            return True
        report(f"key:{Gdk.keyval_name(event.keyval)}")
        return False

    window.connect("key-press-event", key)
    window.connect("destroy", Gtk.main_quit)
    window.show_all()
    field.grab_focus()
    Gtk.main()


def exercise(stage, artifacts):
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    discovery = runtime / "display.txt"
    launcher = runtime / "discover-session"
    launcher.write_text('#!/bin/sh\nset -eu\nprintf "%s\\n" "$DISPLAY" "$XAUTHORITY" > "$1"\nexec "$2"\n')
    launcher.chmod(0o700)
    lib = stage / "lib/mainline-shell"
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_XWAYLAND="1",
               MAINLINE_SHELL_DESKTOP="1", WLR_HEADLESS_OUTPUTS="2", XKB_DEFAULT_LAYOUT="us",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    with ExitStack() as stack:
        wm = stack.enter_context(process([lib / "mainline-compositor", "--headless-test", "--",
                                          launcher, discovery, lib / "native-session-start"], env,
                                         artifacts / "compositor.log"))
        socket = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                          "Mainline Wayland socket", wm)
        wait_for(lambda: discovery.exists() and discovery.stat().st_size, "X11 display and authority path", wm)
        display, authority = discovery.read_text().splitlines()
        assert (stat.S_IMODE(Path(authority).stat().st_mode) == 0o600 and Path(authority).parent == runtime)
        env.update(WAYLAND_DISPLAY=socket, DISPLAY=display, XAUTHORITY=authority)
        control = lib / "mainline-desktop-control"

        def run(*command, **overrides):
            return subprocess.check_output(command, env=dict(env, **overrides), timeout=10)

        def state():
            return json.loads(run(control, "state"))

        def view(title):
            return next((w for w in state()["windows"] if w["title"] == title and w["rect"]["width"] > 0), None)

        run("xdpyinfo")
        unauthenticated = subprocess.run(["xdpyinfo"], env=dict(env, XAUTHORITY=str(runtime / "absent")),
                                        capture_output=True, timeout=5)
        assert unauthenticated.returncode != 0 and b"Authorization required" in unauthenticated.stderr
        assert b"xwayland_shell_v1" not in run("wayland-info")
        run("wlr-randr", "--output", LEFT, "--custom-mode", "1280x900", "--pos", "0,0",
            "--output", RIGHT, "--custom-mode", "1200x900", "--pos", "1280,0")

        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ready"

        def key(code):
            for value in (1, 0):
                keyboard.stdin.write(f"k {code} {value}\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ok"

        def open_editor(title, backend, output, text):
            run(control, "focus-output", output)
            journal = artifacts / (backend + ".events")
            client = stack.enter_context(process([sys.executable, "-B", __file__, "--editor", title, journal, text],
                                                dict(env, GDK_BACKEND=backend), artifacts / (backend + ".log")))
            wait_for(lambda: view(title), title, client)
            assert view(title)["output"] == output
            return client, journal

        native, wl_journal = open_editor(WAYLAND, "wayland", LEFT, WL_TEXT)
        legacy, x_journal = open_editor(X11, "x11", RIGHT, X_TEXT)
        x_window, wl_window = str(view(X11)["id"]), str(view(WAYLAND)["id"])
        assert view(X11)["pid"] == legacy.pid
        assert view(WAYLAND)["pid"] == native.pid

        def has_line(path, value):
            return path.exists() and value in path.read_text().splitlines()

        def focus(window, title):
            run(control, "window", window, "focus")
            wait_for(lambda: view(title)["focused"], "focus " + title, wm)

        key(30)
        wait_for(lambda: has_line(x_journal, "key:a"), "X11 key", legacy)
        assert not has_line(wl_journal, "key:a")
        key(64)  # F6 claims the GTK clipboard.
        wait_for(lambda: has_line(x_journal, "copy"), "X11 selection", legacy)
        focus(wl_window, WAYLAND)
        key(65)
        wait_for(lambda: has_line(wl_journal, f"paste:{X_TEXT}"), "X11 to Wayland clipboard", native)
        key(64)
        wait_for(lambda: has_line(wl_journal, "copy"), "Wayland selection", native)
        focus(x_window, X11)
        key(65)
        wait_for(lambda: has_line(x_journal, f"paste:{WL_TEXT}"), "Wayland to X11 clipboard", legacy)
        run("grim", "-o", RIGHT, artifacts / "01-x11-window.png")
        key(66)  # F8 opens the X11 override-redirect context menu.
        wait_for(lambda: has_line(x_journal, "popup"), "X11 popup", legacy)
        run("grim", "-o", RIGHT, artifacts / "02-x11-popup.png")
        assert {w["title"] for w in state()["windows"]} == {X11, WAYLAND}
        key(1)  # Escape closes the menu and returns input to its window.
        key(48)
        wait_for(lambda: has_line(x_journal, "key:b"), "X11 input after menu dismissal", legacy)

        run(control, "window", x_window, "move", LEFT)
        wait_for(lambda: view(X11)["output"] == LEFT, "move X11 to the neighboring output", wm)
        run(control, "window", x_window, "move", RIGHT)
        wait_for(lambda: view(X11)["output"] == RIGHT, "move X11 back", wm)
        run(control, "window", x_window, "maximize")
        wait_for(lambda: view(X11)["maximized"] and view(X11)["rect"]["width"] == 1200, "X11 maximize", wm)
        run(control, "window", x_window, "maximize")
        wait_for(lambda: not view(X11)["maximized"] and view(X11)["rect"]["width"] == 360, "X11 restore", wm)
        key(67)  # F9 asks GTK/X11 to send the EWMH fullscreen request.
        wait_for(lambda: view(X11)["fullscreen"] and view(X11)["rect"]["height"] == 900, "X11 fullscreen", wm)
        run("grim", "-o", RIGHT, artifacts / "03-x11-fullscreen.png")
        run("grim", "-o", LEFT, artifacts / "04-wayland-neighbor.png")
        run(control, "window", x_window, "fullscreen")
        wait_for(lambda: not view(X11)["fullscreen"], "leave X11 fullscreen", wm)
        run(control, "window", x_window, "minimize")
        wait_for(lambda: view(X11)["hidden"], "X11 minimized", wm)
        focus(x_window, X11)
        assert not view(X11)["hidden"]
        (artifacts / "windows.json").write_text(json.dumps(state(), indent=2) + "\n")

        run(control, "window", x_window, "close")
        assert legacy.wait(timeout=5) == 0
        wait_for(lambda: view(X11) is None and view(WAYLAND) is not None, "X11 close leaves Wayland alive", wm)

    assert not Path(authority).exists()
    (artifacts / "receipt.json").write_text(json.dumps({
        "scope": "isolated headless Mainline Wayland session and authenticated rootless Xwayland",
        "verified": ["cookie permissions and rejection without it", "private xwayland_shell_v1",
                     "X11 application and Wayland application coexist", "X11 hardware key path",
                     "bidirectional UTF-8 Wayland/X11 clipboard", "override-redirect popup and input after dismissal",
                     "cross-output move, maximize and restore",
                     "fullscreen, independent neighboring output, minimize, activate and close",
                     "temporary Xauthority removed at session exit"],
    }, indent=2) + "\n")
    print("PASS authenticated X11 windows, real input, clipboard and workspace coexistence")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--editor"]:
        editor(*sys.argv[2:])
        sys.exit()
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve())
