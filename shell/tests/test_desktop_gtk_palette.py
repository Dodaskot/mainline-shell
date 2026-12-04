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


def relative_luminance(rgb):
    def linear(channel):
        channel /= 255
        return channel / 12.92 if channel <= .04045 else ((channel + .055) / 1.055) ** 2.4

    return sum(weight * linear(channel) for weight, channel in zip((.2126, .7152, .0722), rgb))


def exercise(stage, output, theme, selection, foreground, accent):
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
        wait_for(lambda: visible_colors(capture("selection"), values, selection) > 40,
                 f"{theme} selection color in the panel editor", compositor, timeout=4)
        title = widget(Atspi.Role.LABEL, "Configure panel")
        panel = title.get_parent().get_parent()
        # AT-SPI on Wayland reports coordinates relative to the editor. The
        # overlay is right-aligned, eight pixels below the top panel: 42 pixels
        # floating 4 below the output edge.
        coords = Atspi.CoordType.WINDOW
        size = panel.get_extents(coords)

        def on_screen(node, pad=0):
            bounds = node.get_extents(coords)
            x, y = 1280 - 8 - size.width + bounds.x, 42 + 4 + 8 + bounds.y
            return (x - pad, y - pad, x + bounds.width + pad, y + bounds.height + pad)

        assert checkbox.grab_focus()
        wait_for(lambda: has_state(Atspi.StateType.FOCUSED), "accessible checkbox focus", compositor)
        assert not has_state(Atspi.StateType.CHECKED)
        # The editor keeps Apply to all displays next to the current display.
        box = on_screen(checkbox, 2)
        before = capture("unchecked")
        key(57)  # Space toggles the focused GtkCheckButton.
        wait_for(lambda: has_state(Atspi.StateType.CHECKED), "checkbox checked by Space", compositor)
        pixels_before = visible_colors(before, box, accent)

        def checked_frame():
            path = capture("checked")
            return path if visible_colors(path, box, accent) > pixels_before + 32 else None

        after = wait_for(checked_frame, "painted checked fill in the accent colour", compositor)
        with Image.open(before) as start, Image.open(after) as end:
            region = ImageChops.difference(start.convert("RGB").crop(box), end.convert("RGB").crop(box))
            assert region.getbbox(), "Toggling the checkbox did not change it"

        # Panel modules are tinted rows with Left/Center/Right/Hidden and
        # earlier/later arrows instead of a tree view.
        move = wait_for(lambda: widget(Atspi.Role.PUSH_BUTTON, "Move Clock later"), "panel module order", compositor)
        # Measure before keyboard focus scrolls the rows; AT-SPI reports the
        # unscrolled position inside the viewport.
        row = move.get_parent()
        name = next(child for index in range(row.get_child_count())
                    if (child := row.get_child_at_index(index)).get_role() == Atspi.Role.LABEL)
        x0, y0, x1, y1 = on_screen(name)
        image = capture("module-rows")
        assert move.grab_focus()
        assert visible_colors(image, (x0, y0, x1, y1), foreground) >= 30, (
            f"{theme} module row title did not use the shell foreground")
        text_luminance = relative_luminance(foreground)
        with Image.open(image) as rendered:
            frame = rendered.convert("RGB")
            for row in range(y0 + 2, y1 - 2):
                background = relative_luminance(frame.getpixel((x1 + 8, row)))
                contrast = (max(text_luminance, background) + .05) / (min(text_luminance, background) + .05)
                assert contrast >= 4.5, (theme, contrast)


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    for name, color, foreground, accent in (
            ("graphite", (105, 70, 44), (244, 245, 247), (255, 154, 75)),
            ("daylight", (158, 165, 238), (28, 28, 46), (74, 65, 228)),
            ("aurora", (51, 97, 128), (239, 247, 255), (80, 229, 223)),
            ("amoled", (29, 86, 81), (245, 245, 245), (74, 230, 214))):
        exercise(args.stage.resolve(), args.artifacts.resolve(), name, color, foreground, accent)
        print(f"PASS {name} panel selection color, keyboard checkbox and module row contrast")
