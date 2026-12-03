#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise native mobile gallery, editor and theme storage in a private seat."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time

from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


def run(stage, result):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    with tempfile.TemporaryDirectory(prefix="ml-themes.") as directory, ExitStack() as stack:
        work = Path(directory)
        env = os.environ.copy()
        for name in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK", "AT_SPI_BUS_ADDRESS",
                     "DBUS_SESSION_BUS_ADDRESS", "NO_AT_BRIDGE", "PIPEWIRE_REMOTE", "PIPEWIRE_RUNTIME_DIR", "PULSE_SERVER"):
            env.pop(name, None)
        for name in ("HOME", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"):
            path = work / name.lower()
            path.mkdir(mode=0o700)
            env[name] = str(path)
        config = Path(env["XDG_CONFIG_HOME"]) / "mainline-shell"
        config.mkdir(mode=0o700)
        (config / "settings.json").write_text('{"language":0,"theme":"daylight","effects":2,"animation":5}')
        colors = {"bg": "#101114", "panel": "#191d23", "text": "#ffffff", "muted": "#c2c7d0",
                  "accent": "#f1ae72", "on_accent": "#17151a", "container": "#242937",
                  "hero_top": "#21252b", "hero_bottom": "#191d23"}
        imports = (("fixture-liquid", "Private liquid fixture", "liquid"),
                   ("fixture-aero", "Private Aero fixture", "aero"))
        for code, name, look in imports:
            (Path(env["HOME"]) / f"{code}.a22xtheme").write_text(json.dumps({
                "format": 1, "code": code, "name": name, "look": look, "dark": True, "colors": colors,
            }))
        lib = stage / "lib/mainline-shell"
        env.update(MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_MOBILE_SCALE="2",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={work}/absent-system", LC_ALL="C.UTF-8", LANG="C.UTF-8",
                   GIO_USE_VFS="local", MAINLINE_TRACE_INPUT="1")
        session = stack.enter_context(process([stage / "bin/mainline-shell-mobile", "--headless-test"],
                                              env, result / "session.log"))
        runtime = Path(env["XDG_RUNTIME_DIR"])
        display = wait_for(lambda: next((path for path in runtime.glob("ml-mobile.*/wayland-*")
                                         if path.is_socket()), None), "private Wayland", session)
        env.update(XDG_RUNTIME_DIR=str(display.parent), WAYLAND_DISPLAY=display.name)
        pid_file = display.parent / "mainline-shell/shell.pid"
        renderer = wait_for(lambda: int(pid_file.read_text()) if pid_file.exists() else None, "renderer", session)
        prefix = b"DBUS_SESSION_BUS_ADDRESS="
        address, = (value[len(prefix):] for value in Path(f"/proc/{renderer}/environ").read_bytes().split(b"\0")
                    if value.startswith(prefix))
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = os.fsdecode(address)
        os.environ.pop("AT_SPI_BUS_ADDRESS", None)
        Atspi.init()

        def find(parent, name=None, role=None, pid=None):
            try:
                parent.clear_cache()
                return next((child for index in range(parent.get_child_count())
                             if (child := parent.get_child_at_index(index)) and (name is None or child.get_name() == name)
                             and (role is None or child.get_role() == role)
                             and (pid is None or child.get_process_id() == pid)), None)
            except GLib.Error:
                return None

        app = wait_for(lambda: find(Atspi.get_desktop(0), "Mainline Shell", Atspi.Role.APPLICATION, renderer),
                       "Mobile accessibility tree", session)

        def page(name=None):
            return wait_for(lambda: find(app, name, Atspi.Role.FRAME), f"visible page {name}", session)

        def bounds(frame, name, height=None, *, enabled=False):
            def measured():
                child = find(frame, name)
                if child is None:
                    return None
                try:
                    state = child.get_state_set()
                    if not state.contains(Atspi.StateType.SHOWING) or (
                        enabled and not state.contains(Atspi.StateType.ENABLED)
                    ):
                        return None
                    rect = child.get_extents(Atspi.CoordType.WINDOW)
                except GLib.Error:
                    return None
                if rect.width <= 0 or rect.height <= 0 or (height is not None and rect.height != height):
                    return None
                return rect.x, rect.y, rect.width, rect.height
            readiness = "visible, enabled bounds" if enabled else "visible bounds"
            return wait_for(measured, f"{readiness} for {name}", session)

        control = lib / "mainline-desktop-control"
        modes = lib / "mainline-shell-output-modes"

        def output():
            return json.loads(subprocess.check_output([control, "state"], env=env, timeout=3))["outputs"][0]

        head = output()
        assert head["scale"] == 2, head
        pointer = VirtualPointer(work, env)
        stack.callback(pointer.close)

        def rotate(transform):
            degrees = "0" if transform == "normal" else transform
            subprocess.run([modes, "--transform", head["name"], degrees], env=env, check=True, timeout=4)
            wait_for(lambda: output()["transform"] == transform, "touch output transform", session)
            time.sleep(.28)

        def move(x, y):
            state = output()
            width, height = (state["rect"][key] for key in ("width", "height"))
            pointer.send(f"move {x} {y} {width} {height}")

        def click(x, y):
            move(x, y)
            time.sleep(.045)
            pointer.send("press")
            time.sleep(.045)
            pointer.send("release")

        def tap(frame, name, height=None):
            box = bounds(frame, name, height, enabled=True)
            x, y, w, h = box
            click(x+w//2, y+h//2)
            return box

        def scroll(x, y, amount):
            move(x, y)
            pointer.send(f"scroll {amount}")
            time.sleep(.15)

        def snap(name):
            time.sleep(.09)
            subprocess.run(["grim", result / (name + ".png")], env=env, check=True, timeout=4)

        def active(name):
            def updated():
                frame = find(app, "Theme", Atspi.Role.FRAME)
                return frame is not None and frame.get_description().endswith(name)
            return wait_for(updated, f"active theme {name}", session)

        def slider(frame, name, desired):
            x, y, w, h = bounds(frame,name,48)
            assert w >= 48, (x, y, w, h)
            value = find(frame, name).get_value_iface()
            assert value is not None and value.set_current_value(desired)
            wait_for(lambda: int(value.get_current_value()) == desired, f"editor value {name}={desired}", session)
            return [x, y, w, h]

        rotate("90")
        tap(page("Home"), "Settings", 48)
        tap(page("Settings"), "Appearance")
        tap(page("Appearance"), "Theme")
        themes = page("Theme")
        portrait = {name: bounds(themes, name, 48) for name in ("Back", "Edit current theme", "Add a theme from a file", "Create theme")}
        snap("portrait-gallery")
        tap(themes, "Graphite")
        active("Graphite")
        scroll(300, 410, 60)
        tap(themes, "Undo", 48)
        active("Daylight")
        scroll(300, 410, -60)
        tap(themes, "Create theme", 48)
        editor = page("Theme editor")
        assert bounds(editor,"Colors",48)[2] >= 48
        assert bounds(editor,"Tiles",48)[2] >= 48
        snap("portrait-colors")
        tap(editor, "Next", 48)
        bounds(editor, "Selection", 48)
        tap(editor, "Previous", 48)
        tap(editor, "Text", 48)
        click(18, 401)
        tap(editor, "Save", 48)
        bounds(editor, "Save anyway", 48)
        snap("portrait-contrast-warning")
        click(18, 510)
        tap(editor, "Name · My theme", 48)
        name_page = page("Theme name")
        name_entry = wait_for(lambda: find(name_page, "Name", Atspi.Role.ENTRY), "theme name entry", session)
        assert name_entry.get_editable_text_iface().set_text_contents("Mobile editor fixture")
        snap("portrait-name")
        tap(name_page, "Done")
        editor = page("Theme editor")
        tap(editor, "Tiles", 48)
        snap("portrait-tiles")
        rotate("normal")
        editor = page("Theme editor")
        assert bounds(editor,"Tiles",48)[2] >= 48
        snap("landscape-tiles")
        scroll(30, 230, 60)
        corner = slider(editor,"Border width",3)
        tap(editor, "List", 48)
        snap("landscape-shape-controls")
        tap(editor, "Save", 48)
        active("Mobile editor fixture")
        assert list((config / "themes").glob("custom-*.theme"))
        rotate("270")
        themes = page("Theme")
        for code, name, look in imports:
            tap(themes, "Add a theme from a file", 48)
            try:
                volumes = page("Storage volumes")
                # A cached Home row can be visible during the fresh inventory.
                # Wait until it can accept the click before looking for the file.
                tap(volumes, "Home")
                files = page("Files")
                tap(files, f"{code}.a22xtheme")
                active(name)
            except RuntimeError:
                snap(f"import-{look}-timeout")
                raise
            installed = config / "themes" / f"{code}.theme"
            assert installed.is_file(), (code, look)
            flags = int.from_bytes(installed.read_bytes()[8:12], "little")
            assert bool(flags & 16) == (look == "aero"), (code, flags)
            themes = page("Theme")
            snap(f"import-{look}")
        scroll(300, 390, 80)
        tap(themes, "Remove theme · Private Aero fixture", 48)
        tap(themes, "Remove theme · Private Aero fixture", 48)
        wait_for(lambda: not (config / "themes/fixture-aero.theme").exists(), "remove imported theme", session)
        assert (config / "themes/fixture-liquid.theme").is_file()
        return {"portrait_lp": portrait, "landscape_border_slider_lp": corner, "scale": head["scale"],
                "themes": ["Daylight", "Graphite", "Mobile editor fixture", *[n for _, n, _ in imports]],
                "built_in_undo": True, "contrast_gate_visible": True, "editor_saved": True,
                "private_aero_format_import_and_remove": True}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--results", type=Path, required=True)
    args = parser.parse_args()
    result = args.results.resolve()
    result.mkdir(parents=True, exist_ok=True)
    report = run(args.stage.resolve(), result)
    (result / "receipt.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report))


if __name__ == "__main__":
    main()
