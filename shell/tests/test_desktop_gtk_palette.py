#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the staged panel editor's GTK controls on a private Wayland display."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import select
import subprocess

import gi
from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


def visible_colors(path, bounds, target):
    with Image.open(path) as image:
        pixels = image.convert("RGB").crop(bounds)
    return sum(count for count, color in pixels.getcolors(pixels.width * pixels.height)
               if all(abs(a - b) <= 2 for a, b in zip(color, target)))


def exercise(stage, output, theme, selection):
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = Path(os.environ["XDG_CONFIG_HOME"])
    settings = config / "mainline-shell"
    gtk = config / "gtk-3.0"
    settings.mkdir(parents=True, exist_ok=True)
    gtk.mkdir(exist_ok=True)
    (settings / "settings.json").write_text(json.dumps({"theme": theme, "language": 0, "animation": 5}))
    (gtk / "settings.ini").write_text("[Settings]\ngtk-theme-name=Adwaita\ngtk-application-prefer-dark-theme=false\n")
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_NESTED="1",
               MAINLINE_SHELL_DESKTOP="1", GDK_BACKEND="wayland", WLR_HEADLESS_OUTPUTS="1",
               GTK_USE_PORTAL="0", LANG="C.UTF-8", LC_ALL="C.UTF-8", LANGUAGE="en",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system",
               PIPEWIRE_RUNTIME_DIR=str(runtime), MAINLINE_SHELL_IIO_ROOT=str(runtime / "absent-iio"))
    for key in ("GTK_THEME", "PIPEWIRE_REMOTE", "PULSE_SERVER", "MAINLINE_SHELL_SESSION_PROFILE"):
        env.pop(key, None)

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test", "--",
                                                   lib / "native-session-start"], env, output / f"{theme}.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                                          "desktop palette display", compositor)
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keys = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                    stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keys.terminate)
        assert select.select([keys.stdout], [], [], 3)[0] and keys.stdout.readline().strip() == "ready"
        Atspi.init()
        registry = Atspi.get_desktop(0)

        def find(parent, role, name):
            parent.clear_cache()
            for index in range(parent.get_child_count()):
                child = parent.get_child_at_index(index)
                if child:
                    if child.get_role() == role and child.get_name() == name:
                        return child
                    if found := find(child, role, name):
                        return found
            return None

        def widget(role, name):
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                return find(registry, role, name)
            except GLib.Error:
                return None

        def click(x, y, prefix=""):
            pointer.send(f"move {x} {y} 1280 720")
            pointer.send(prefix + "press")
            pointer.send(prefix + "release")

        def key(code):
            for value in (1, 0):
                keys.stdin.write(f"k {code} {value}\n")
                keys.stdin.flush()
                assert select.select([keys.stdout], [], [], 3)[0] and keys.stdout.readline().strip() == "ok"

        def capture(name):
            image = output / f"{theme}-{name}.png"
            subprocess.run(["grim", "-l", "1", image], env=env, check=True, timeout=3)
            return image

        wait_for(lambda: widget(Atspi.Role.PUSH_BUTTON, "Quick settings"), "top panel", compositor)
        click(279, 17, "right-")
        menu = wait_for(lambda: widget(Atspi.Role.MENU_ITEM, "Configure panel"), "panel context menu", compositor)
        assert menu.do_action(0)
        checkbox = wait_for(lambda: widget(Atspi.Role.CHECK_BOX, "Apply to all displays"), "editor checkbox", compositor)

        def has_state(state):
            checkbox.clear_cache()
            return checkbox.get_state_set().contains(state)

        values = (650, 100, 1272, 300)
        footer = (650, 420, 1272, 650)
        wait_for(lambda: visible_colors(capture("selection"), values, selection) > 40,
                 f"{theme} selection color in the panel editor", compositor, timeout=4)
        assert checkbox.grab_focus()
        wait_for(lambda: has_state(Atspi.StateType.FOCUSED), "accessible checkbox focus", compositor)
        assert not has_state(Atspi.StateType.CHECKED)
        before = capture("unchecked")
        key(57)  # Space toggles the focused GtkCheckButton.
        wait_for(lambda: has_state(Atspi.StateType.CHECKED), "checkbox checked by Space", compositor)
        pixels_before = visible_colors(before, footer, selection)

        def checked_frame():
            path = capture("checked")
            return path if visible_colors(path, footer, selection) > pixels_before + 32 else None

        after = wait_for(checked_frame, "painted checked fill", compositor)
        with Image.open(before) as start, Image.open(after) as end:
            region = ImageChops.difference(start.convert("RGB").crop(footer), end.convert("RGB").crop(footer))
            assert region.getbbox(), "Toggling the checkbox did not change the editor footer"


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    for name, color in (("graphite", (105, 70, 44)), ("daylight", (158, 165, 238))):
        exercise(args.stage.resolve(), args.artifacts.resolve(), name, color)
        print(f"PASS {name} panel selection color and keyboard checkbox toggle")
