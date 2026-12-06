#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Back on the phone returns to the page the current one was entered from.

The owner's report of 2026-12-04: Back climbed Files' hierarchy (a parent folder, the volume's
page, the list of volumes) instead of returning Home, and the photo picker opened by Wallpaper
returned to the Theme page it had only passed through. Each route below is walked in and then
back, with the page's own Back key and with the hardware or gesture Back, and the pages met on
the way back must be the pages passed on the way in, in reverse.
"""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import time

from private_bus import start_private_test

from test_motion_wayland import process  # noqa: E402
from test_sway_session import VirtualPointer, wait_for  # noqa: E402

import gi  # noqa: E402

gi.require_version("Atspi", "2.0")
from gi.repository import Atspi, GLib  # noqa: E402

WIDTH, HEIGHT = 540, 1204  # the A22 5G at its scale of 2: Home shows Continue without scrolling


def exercise(stage, result):
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    lib = stage / "lib/mainline-shell"
    home = runtime / "home"
    for folder in ("Documents", "Pictures"):
        (home / folder).mkdir(parents=True)
    (home / "Documents" / "Notes").mkdir()
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    (config / "settings.json").write_text(json.dumps({"theme": "daylight", "language": 0, "animation": 5,
                                                       "effects": 0, "glass_motion": False}))
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_SESSION_PROFILE="mobile", MAINLINE_SHELL_MOBILE_SCALE="2", MAINLINE_SHELL_NESTED="1",
               MAINLINE_SHELL_GPU="0", MAINLINE_SHELL_HELPER=str(lib / "desktop.py"), WLR_HEADLESS_OUTPUTS="1",
               WLR_RENDERER="pixman", GDK_BACKEND="wayland", GTK_USE_PORTAL="0", LC_ALL="C.UTF-8", LANG="C.UTF-8",
               LANGUAGE="en", XDG_CURRENT_DESKTOP="Mainline", XDG_SESSION_DESKTOP="mainline-shell-mobile",
               XDG_SESSION_TYPE="wayland", DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system",
               PATH=f"{stage / 'bin'}:{lib}:{os.environ['PATH']}")
    for key in ("MAINLINE_SHELL_DESKTOP", "MAINLINE_SHELL_IDLE_PID", "MAINLINE_SHELL_MOBILE_POWER_BUTTON_LOCK"):
        env.pop(key, None)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    state_dir = runtime / "mainline-shell"

    def renderer():
        try:
            return int((state_dir / "shell.pid").read_text())
        except (OSError, ValueError):
            return None

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"], env,
                                                 result / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()),
                                                       None), "private Wayland", compositor)
        subprocess.run(["wlr-randr", "--output", "HEADLESS-1", "--custom-mode", f"{WIDTH * 2}x{HEIGHT * 2}@60Hz",
                        "--scale", "2"], env=env, check=True, timeout=5)
        session = stack.enter_context(process(["bash", lib / "mobile-session-start"], env, result / "session.log"))
        wait_for(renderer, "mobile renderer", session, timeout=30)
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        Atspi.init()

        def shell():
            desktop = Atspi.get_desktop(0)
            for index in range(desktop.get_child_count()):
                child = desktop.get_child_at_index(index)
                if child and child.get_name() == "Mainline Shell":
                    return child
            return None

        def page():
            try:
                app = shell()
                if app is None:
                    return None
                app.clear_cache()
                frame = app.get_child_at_index(0) if app.get_child_count() else None
                if frame is None:
                    return None
                frame.clear_cache()
                return frame
            except GLib.Error:
                return None

        def page_name():
            frame = page()
            try:
                return frame.get_name() if frame else None
            except GLib.Error:
                return None

        def control(name):
            frame = page()
            if frame is None:
                return None
            try:
                for index in range(frame.get_child_count()):
                    child = frame.get_child_at_index(index)
                    if child and child.get_name() == name and child.get_role() != Atspi.Role.FRAME:
                        area = child.get_extents(Atspi.CoordType.WINDOW)
                        # a key is not offered while the page still reads its folder
                        if area.width > 1 and area.height > 1 and \
                                child.get_state_set().contains(Atspi.StateType.SENSITIVE):
                            return area
            except GLib.Error:
                return None
            return None

        def click(x, y):
            pointer.send(f"move {x} {y} {WIDTH} {HEIGHT}")
            pointer.send("press")
            pointer.send("release")

        def tap(name):
            area = wait_for(lambda: control(name), f"control {name!r} on {page_name()!r}", session)
            click(area.x + area.width // 2, area.y + area.height // 2)

        def arrive(name, how):
            try:
                wait_for(lambda: page_name() == name, f"{how} page {name!r}", session, timeout=12)
            except RuntimeError as error:
                raise AssertionError(f"{how} page {name!r}, but the shell shows {page_name()!r}") from error
            time.sleep(.7)  # the page's transition and its first read end before the next touch

        def go(control_name, name):
            tap(control_name)
            arrive(name, f"{control_name!r} opens")

        def back_key(name):
            tap("Back")
            arrive(name, "the page's Back returns to")

        def back_gesture(name):
            pointer.send("back-press")
            pointer.send("back-release")
            arrive(name, "the hardware Back returns to")

        def listed(present, absent=None):
            wait_for(lambda: control(present) and not (absent and control(absent)), f"a folder listing {present!r}",
                     session)
            time.sleep(.6)  # Files offers its keys again once the folder's read has ended

        def show(target, name):
            os.kill(renderer(), target)
            arrive(name, "the shell shows")

        routes = []
        arrive("Home", "the session starts on")

        # Home > Files > a folder: Back steps to the folder Files opened in, then Home.
        go("Files", "Files")
        listed("Documents")
        tap("Documents")
        listed("Notes")
        tap("Back")
        listed("Documents", "Notes")  # the folder Files opened in
        back_key("Home")
        routes.append("home-files-folder")

        # Home > Continue (Files resumed in a deeper folder): Back returns Home at once, not up the tree.
        go("Files", "Files")
        listed("Documents")
        tap("Documents")
        listed("Notes")
        show(signal.SIGUSR2, "Home")
        go("Resume Files", "Files")
        listed("Notes")  # resumed in Documents
        back_gesture("Home")
        routes.append("home-continue-files")

        # The same with the page's own key: no parent folder, volume page or list of volumes on the way.
        go("Resume Files", "Files")
        listed("Notes")  # resumed in Documents
        back_key("Home")
        routes.append("home-continue-files-key")

        # Settings > Appearance > Theme and back, page by page.
        show(signal.SIGRTMIN + 2, "Panel")
        go("Settings", "Settings")
        go("Appearance", "Appearance")
        go("Theme", "Theme")
        back_key("Appearance")
        back_gesture("Settings")
        routes.append("settings-appearance-theme")

        # Appearance > Wallpaper opens the photo picker through the Theme page: Back returns to Appearance.
        go("Appearance", "Appearance")
        go("Wallpaper", "Storage volumes")
        back_key("Appearance")
        go("Wallpaper", "Storage volumes")
        back_gesture("Appearance")
        back_key("Settings")
        back_key("Home")
        routes.append("appearance-wallpaper-picker")

        # Apps > Windows: the overview opened over Apps sinks back to Apps, then Home.
        show(signal.SIGRTMIN, "Applications")
        go("Windows", "Windows")
        back_gesture("Applications")
        back_gesture("Home")
        routes.append("apps-overview")

        assert compositor.poll() is None and session.poll() is None
        return {"routes": routes, "geometry": [WIDTH, HEIGHT]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True, help="staged prefix, e.g. /tmp/stage/usr")
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args([a for a in sys.argv[1:] if a != "--private-bus"])
    args.artifacts.mkdir(parents=True, exist_ok=True)
    receipt = exercise(args.stage.resolve(), args.artifacts.resolve())
    (args.artifacts / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps(receipt))


if __name__ == "__main__":
    start_private_test()
    main()
