#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the native panel and shortcut editors via their installed session entry points."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import select
import subprocess

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import wait_for


def luminance(color):
    def linear(channel):
        value = channel / 255
        return value / 12.92 if value <= .04045 else ((value + .055) / 1.055) ** 2.4
    return sum(weight * linear(value) for weight, value in zip((.2126, .7152, .0722), color))


def exercise(stage, out, theme, foreground):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = Path(os.environ["XDG_CONFIG_HOME"])
    settings = config / "mainline-shell"
    settings.mkdir(parents=True, exist_ok=True)
    (settings / "settings.json").write_text(json.dumps(dict(theme=theme, language=0, animation=5, effects=0)))
    (config / "i3").mkdir(exist_ok=True)
    (config / "i3/config").write_text("bindsym Mod4+F6 kill\noutput HEADLESS-1 scale 1\n")
    lib = stage / "lib/mainline-shell"
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_NESTED="1",
               MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_SESSION="1", MAINLINE_SHELL_DESKTOP="1", WLR_HEADLESS_OUTPUTS="1",
               PATH=f"{stage / 'bin'}:{os.environ['PATH']}", LANG="C.UTF-8", LANGUAGE="en",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", PIPEWIRE_RUNTIME_DIR=str(runtime))
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    registry = Atspi.get_desktop(0)
    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"], env, out / f"{theme}.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                                          "private Wayland", server)

        def run(*args):
            return subprocess.check_output(args, env=env, timeout=6)

        run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", "1920x1080@60Hz", "--scale", "1.5")
        panel = stack.enter_context(process([lib / "native-session-start"], env, out / f"{theme}-panel.log"))
        keys = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                    stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keys.terminate)
        assert select.select([keys.stdout], [], [], 4)[0] and keys.stdout.readline().strip() == "ready"

        def key(code):
            for value in (1, 0):
                keys.stdin.write(f"k {code} {value}\n")
                keys.stdin.flush()
                assert select.select([keys.stdout], [], [], 4)[0] and keys.stdout.readline().strip() == "ok"

        def lookup(name, parent=None, role=None):
            while GLib.MainContext.default().iteration(False):
                pass
            def visit(root):
                root.clear_cache()
                for i in range(root.get_child_count()):
                    n = root.get_child_at_index(i)
                    if not n:
                        continue
                    n.clear_cache()
                    if n.get_name() == name and (role is None or n.get_role() == role):
                        return n
                    if found := visit(n):
                        return found
                return None
            try:
                return visit(parent or registry)
            except GLib.Error:
                return None

        def node(name, frame=None, role=None):
            return wait_for(lambda: lookup(name, frame, role), name, panel)

        def click(name, frame):
            action = node(name, frame).get_action_iface()
            assert action and action.do_action(0), name

        def bus_open(kind):
            run("gdbus", "call", "--session", "--dest", "org.dodaskot.MainlineShell.Desktop",
                "--object-path", "/org/dodaskot/MainlineShell/Desktop",
                "--method", "org.dodaskot.MainlineShell.Desktop1.Open", kind)

        def capture(name):
            path = out / f"{theme}-{name}.png"
            run("grim", "-o", "HEADLESS-1", path)
            with Image.open(path) as image:
                return image.convert("RGB")

        def crop(image, frame, item):
            box = item.get_extents(Atspi.CoordType.WINDOW)
            popup = frame.get_extents(Atspi.CoordType.WINDOW)
            x, y = 1280 - 8 - popup.width + box.x, 42 + 4 + 8 + box.y
            scale = image.width / 1280
            return image.crop(tuple(round(v * scale) for v in (x, y, x + box.width, y + box.height)))

        app = node("Mainline Shell panel — HEADLESS-1")
        bus_open("editor")
        editor = node("Configure panel", app)
        toggle = node("Apply to all displays", editor)
        assert toggle.get_role() == Atspi.Role.TOGGLE_BUTTON
        assert not toggle.get_state_set().contains(Atspi.StateType.CHECKED)
        assert toggle.get_component_iface().grab_focus()
        before = crop(capture("unchecked"), editor, toggle)
        key(57)

        def checked():
            item = lookup("Apply to all displays", editor)
            return item if item and item.get_state_set().contains(Atspi.StateType.CHECKED) else None
        active = wait_for(checked, "keyboard toggles all-display scope", panel)
        after = crop(capture("checked"), editor, active)
        diff = ImageChops.difference(before, after).convert("L")
        assert sum(diff.histogram()[5:]) > 32, "Toggle state changed without a visible indication"
        click("Modules", editor)
        clock = node("Clock", editor)
        assert clock.get_description() in ("Left", "Center", "Right", "Hidden")
        row = crop(capture("module-rows"), editor, clock)
        # Only the title line (after the glyph) and its local tile ground.
        swatch = row.crop((72, 5, min(280, row.width), round(row.height * .51)))
        colors = sorted(swatch.getcolors(swatch.width * swatch.height), reverse=True)
        ink = sum(count for count, rgb in colors if all(abs(a - b) <= 8 for a, b in zip(foreground, rgb)))
        assert ink >= 20, (theme, ink, colors[:8])
        background = colors[0][1]
        light, dark = sorted((luminance(background), luminance(foreground)), reverse=True)
        contrast = (light + .05) / (dark + .05)
        assert contrast >= 4.5, (theme, contrast, background)
        if theme == "graphite":
            bus_open("bindings")
            frame = node("Keyboard shortcuts", app)
            click("Copy profile", frame)
            wait_for(lambda: (item := lookup("Keyboard profile", frame)) and "copy" in (item.get_description() or ""),
                     "new named draft", panel)
            click("Import i3/Sway config", frame)
            node("Import diagnostics", frame)
            click("Mainline keybindings profile", frame)
            def editable():
                item = lookup("Mainline keybindings profile", frame)
                return item if item and item.get_role() == Atspi.Role.ENTRY else None
            field = wait_for(editable, "native editable source", panel)
            text = Atspi.Text.get_text(field, 0, -1)
            assert "F6" in text and "kill" in text
            assert Atspi.EditableText.set_text_contents(field, "bindsym Super+F7 mainline quick\n")
            click("Save", frame)
            click("Apply", frame)
            store = settings / "desktop-key-profiles.json"
            wait_for(store.exists, "publish keyboard profiles", panel)
            saved = json.loads(store.read_text())
            assert saved["profiles"][saved["active"]] == "bindsym Super+F7 mainline quick\n", saved
            capture("bindings-applied")

            # Reload the same renderer in Ukrainian. Use accessible actions to
            # navigate from the editor to bindings, then inspect the audio leaf.
            click("Close", frame)
            (settings / "settings.json").write_text(json.dumps(dict(theme=theme, language=1, animation=5, effects=0)))
            node("Швидкі налаштування", app, Atspi.Role.PUSH_BUTTON)
            bus_open("editor")
            editor = node("Налаштувати панель", app, Atspi.Role.FRAME)
            node("Поворот екрана", editor)
            node("Застосувати до всіх екранів", editor, Atspi.Role.TOGGLE_BUTTON)
            click("Клавіатурні скорочення", editor)
            frame = node("Клавіатурні скорочення", app, Atspi.Role.FRAME)
            node("Профіль клавіш", frame)
            click("Дія для Super+F7", frame)
            click("Пошук програм", frame)
            node("Скорочення для «Пошук програм»", frame)
            capture("uk-bindings")
            click("Імпортувати конфігурацію i3/Sway", frame)
            source = config / "i3/config"
            node(f"{source}:2  Іншу директиву пропущено output", frame, Atspi.Role.LABEL)
            bus_open("audio")
            frame = node("Звук", app, Atspi.Role.FRAME)
            node("Програми", frame, Atspi.Role.LABEL)
            capture("uk-audio")
            click("Закрити", frame)
            (settings / "settings.json").write_text(json.dumps(dict(theme=theme, language=2, animation=5, effects=0)))
            node("Schnelleinstellungen", app, Atspi.Role.PUSH_BUTTON)
            bus_open("bindings")
            frame = node("Tastenkürzel", app, Atspi.Role.FRAME)
            click("Aktion für Super+F7", frame)
            click("Anwendungen suchen", frame)
            node("Tastenkürzel für Anwendungen suchen", frame)
            capture("de-bindings")
        return dict(theme=theme, foreground=foreground, background=background, contrast=contrast, ink_pixels=ink)


def main():
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    out = args.artifacts.resolve()
    out.mkdir(parents=True, exist_ok=True)
    results = []
    for name, rgb in (("graphite", (244, 245, 247)), ("daylight", (28, 28, 46)),
                      ("aurora", (240, 246, 252)), ("amoled", (245, 245, 245))):
        results.append(exercise(args.stage.resolve(), out, name, rgb))
    (out / "palette.json").write_text(json.dumps(results, indent=2) + "\n")


if __name__ == "__main__":
    main()
