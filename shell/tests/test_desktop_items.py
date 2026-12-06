#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Use the native dock, desktop menu and widgets in an isolated Wayland login."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import subprocess

from PIL import Image, ImageChops
from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


def exercise(stage, output):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    home.mkdir()
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(mode=0o700,parents=True)
    (config / "settings.json").write_text('{"theme":"daylight","language":0,"animation":5,"effects":2}')
    widgets = config / "desktop-widgets.json"
    wallpaper = config / "wallpaper.png"

    def replace_widget(title):
        temporary = widgets.with_suffix(".tmp")
        temporary.write_text(json.dumps({"backup": {"title": title, "value": "Ready", "detail": "Local drive"}}))
        temporary.replace(widgets)

    def set_wallpaper(color):
        temporary = wallpaper.with_name("new-wallpaper.png")
        Image.new("RGB", (64, 64), color).save(temporary)
        temporary.replace(wallpaper)

    replace_widget("Backup fixture")
    set_wallpaper((26, 63, 115))
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DESKTOP="1",
               MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_GPU="0", WLR_RENDERER="pixman",
               WLR_HEADLESS_OUTPUTS="1", LC_ALL="C.UTF-8", LANGUAGE="en", SHELL="/bin/bash",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"], env,
                                             output / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                                          "native Wayland socket", server)
        subprocess.run(["wlr-randr", "--output", "HEADLESS-1", "--custom-mode", "1440x900@60Hz"],
                       env=env, check=True, timeout=5)

        def chrome(name):
            return stack.enter_context(process(["python3", "-B", lib / "desktop_chrome.py"], env, output / f"{name}.log"))

        session = chrome("chrome")
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        Atspi.init()
        registry = Atspi.get_desktop(0)

        def children(node):
            node.clear_cache()
            return [node.get_child_at_index(i) for i in range(node.get_child_count())]

        def node(frame, name=None):
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                for app in children(registry):
                    for part in children(app):
                        if part and part.get_name() == frame:
                            if name is None:
                                return part
                            for control in children(part):
                                if control and control.get_name() == name:
                                    return control
            except GLib.Error:
                return None

        def named(frame, name=None):
            return wait_for(lambda: node(frame, name), f"{frame} / {name}", server)

        def click(x, y, right=False):
            pointer.send(f"move {int(x)} {int(y)} 1440 900")
            prefix = "right-" if right else ""
            pointer.send(prefix + "press")
            pointer.send(prefix + "release")

        def activate(frame, label):
            assert named(frame, label).do_action(0)

        def box(item):
            return item.get_extents(Atspi.CoordType.WINDOW)

        def screenshot(name):
            path = output / f"{name}.png"
            subprocess.run(["grim", "-o", "HEADLESS-1", path], env=env, timeout=5, check=True)
            return path

        dock = named("Dock")
        home_key = box(named("Dock", "Home"))
        dock_box = box(dock)
        click((1440-dock_box.width)/2+home_key.x+home_key.width/2, 900-10-dock_box.height+home_key.y+home_key.height/2)
        named("Home", "Search applications")
        assert not node("Home", "Close")
        screenshot("home-panel")
        state = json.loads(subprocess.check_output([lib / "mainline-desktop-control", "state"], env=env, timeout=5))
        assert state["windows"] == [], state["windows"]
        activate("Home", "Search applications")

        launcher = box(named("Applications"))
        files_key = box(named("Applications", "Files"))
        click((1440-launcher.width)/2+files_key.x+files_key.width/2,
              900-102-launcher.height+files_key.y+files_key.height/2, right=True)
        activate("Applications", "Add to desktop")
        named("Wallpaper", "Files")
        wait_for(lambda: node("Applications") is None, "launcher closes after adding a shortcut", server)
        click(230, 206, right=True)
        activate("Desktop", "Add widget")
        activate("Desktop widgets", "Backup fixture")
        entry = named("Wallpaper", "Backup fixture")
        location = box(entry)
        assert (location.width, location.height) == (128, 88)
        first = screenshot("widgets-blue")
        set_wallpaper((208, 112, 50))

        def updated_wallpaper():
            path = screenshot("widgets-warm")
            with Image.open(path) as image:
                return path if image.getpixel((55, 450))[:3] == (208, 112, 50) else None

        second = wait_for(updated_wallpaper, "updated live wallpaper", server)
        interior = (location.x+location.width-24, location.y+35, location.x+location.width-10, location.y+53)
        with Image.open(first) as blue, Image.open(second) as warm:
            assert ImageChops.difference(blue.crop(interior).convert("RGB"),warm.crop(interior).convert("RGB")).getbbox()

        replace_widget("Backup updated")
        entry = named("Wallpaper", "Backup updated")
        click(location.x+location.width/2,location.y+location.height/2,right=True)
        activate("Desktop item", "Move")
        wait_for(lambda: node("Desktop item") is None, "move menu closed", server)
        click(650, 395)
        moved = wait_for(lambda: (entry := node("Wallpaper", "Backup updated")) and box(entry).x >= 560 and box(entry),
                         "widget moved to a different grid slot", server)
        session.terminate()
        session.wait(timeout=5)
        chrome("chrome-restarted")
        restored = named("Wallpaper", "Backup updated")
        assert box(restored).x == moved.x and box(restored).y == moved.y
        screenshot("desktop-restored")
        click(moved.x+moved.width/2,moved.y+moved.height/2,right=True)
        activate("Desktop item", "Remove from desktop")
        wait_for(lambda: node("Wallpaper", "Backup updated") is None, "widget removed", server)
        named("Wallpaper", "Files")
        (output / "desktop-profile.json").write_text((config / "desktop.json").read_text())


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve())
