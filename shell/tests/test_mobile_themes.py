#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise native mobile gallery, editor and theme storage in a private seat."""
import argparse
from contextlib import ExitStack
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
from PIL import Image

from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


def preview_label(path, layout):
    # This fixture uses a 360 × 640 lp portrait at 2×. The label is in the
    # right card in the grid and the second full-width row in the list.
    region = (382, 426, 562, 472) if layout == "tiles" else (144, 444, 320, 491)
    with Image.open(path) as frame:
        if frame.size != (720, 1280):
            return ""
        crop = io.BytesIO()
        frame.crop(region).save(crop, format="PNG")
    return subprocess.run(["tesseract", "stdin", "stdout", "-l", "eng", "--psm", "7"],
                          input=crop.getvalue(), capture_output=True, check=True, timeout=5,
                          env=dict(os.environ, OMP_THREAD_LIMIT="1")).stdout.decode().strip()


def delayed_inventory_lib(lib, work):
    """Run the real filesystem helper through a gate private to this test."""
    isolated = work / "lib"
    isolated.mkdir()
    for path in lib.iterdir():
        if path.name != "files.py":
            (isolated / path.name).symlink_to(path)
    script = f"""
from pathlib import Path
import os
import runpy
import sys
import time

work = Path({str(work)!r})
if "inventory" in sys.argv[1:]:
    (work / f"inventory-{{os.getpid()}}").touch()
    deadline = time.monotonic() + 8
    while (work / "pause-inventory").exists() and time.monotonic() < deadline:
        time.sleep(.025)
runpy.run_path({str(lib / "files.py")!r}, run_name="__main__")
"""
    (isolated / "files.py").write_text(script)
    return isolated


def run(stage, result, volume_picker=False):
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
        if volume_picker:
            lib = delayed_inventory_lib(lib, work)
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

        def capture_preview(layout):
            name = "portrait-" + layout
            path = result / (name + ".png")
            first = result / (name + "-first-rejected.png")
            first.unlink(missing_ok=True)

            def presented():
                subprocess.run(["grim", path], env=env, check=True, timeout=4)
                if preview_label(path, layout) == "Terminal":
                    return True
                if not first.exists():
                    shutil.copyfile(path, first)
                return False
            wait_for(presented, f"Terminal label painted in {layout} preview", session)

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

        def verify_volume_picker():
            home = Path(env["HOME"])
            gate = work / "pause-inventory"
            controls = {}

            def volume_button(frame, name):
                button = find(frame, name, Atspi.Role.PUSH_BUTTON)
                return button if button and button.get_extents(Atspi.CoordType.WINDOW).height == 48 else None

            def inventory_count():
                return len(list(work.glob("inventory-*")))

            def cached_after(start, orientation, replace_home=False):
                count = inventory_count()
                gate.touch()
                start()
                volumes = page("Storage volumes")
                wait_for(lambda: inventory_count() > count, "real inventory helper waiting", session)
                wait_for(lambda: volumes.get_description() == "Reading storage volumes...",
                         "announced pending volume inventory", session)
                entry = wait_for(lambda: volume_button(volumes, "Home"), "cached Home row", session)
                assert not entry.get_state_set().contains(Atspi.StateType.SENSITIVE)
                assert not find(volumes, "Linux filesystem").get_state_set().contains(Atspi.StateType.SENSITIVE)
                entry.get_action_iface().do_action(0)
                assert page("Storage volumes") and gate.exists()
                x, y, w, h = bounds(volumes, "Home", 48)
                assert w >= 48
                assert not find(volumes, "Refresh volumes").get_state_set().contains(Atspi.StateType.SENSITIVE)
                snap(f"{orientation}-pending")
                move(x+w//2,y+h//2)
                time.sleep(.06)
                pointer.send("press")
                if replace_home:
                    old_home = home.with_name("previous-home")
                    home.rename(old_home)
                    shutil.copytree(old_home,home)
                gate.unlink()
                ready = bounds(volumes, "Home", 48, enabled=True)
                pointer.send("release")
                time.sleep(.20)
                assert page("Storage volumes")
                if replace_home:
                    wait_for(lambda: entry.get_state_set().contains(Atspi.StateType.DEFUNCT),
                             "cached row invalidated by new volume identity", session)
                assert (x, y, w, h) == ready
                return volumes

            def measure(volumes, orientation):
                boxes = {name: bounds(volumes, name, 48, enabled=True)
                         for name in ("Home", "Linux filesystem", "Back", "Refresh volumes")}
                home_box, root_box = boxes["Home"], boxes["Linux filesystem"]
                width, height = (output()["rect"][key] for key in ("width", "height"))
                for x, y, w, h in boxes.values():
                    assert 0 <= x < x+w <= width and 0 <= y < y+h <= height and w >= 48
                root = find(volumes, "Linux filesystem")
                assert "Mounted read-only" in root.get_description()
                if orientation == "portrait":
                    assert home_box[0] == root_box[0] and home_box[1] != root_box[1], boxes
                else:
                    assert home_box[0] != root_box[0] and home_box[1] == root_box[1], boxes
                controls[orientation] = boxes
                snap(f"{orientation}-ready")

            rotate("90")
            tap(page("Home"),"Files")
            files=page("Files")
            tap(files,"Folder actions",48)
            tap(files,"Volumes",48)
            volumes=page("Storage volumes")
            bounds(volumes,"Home",48,enabled=True)
            volumes=cached_after(lambda:tap(volumes,"Refresh volumes",48),"portrait",replace_home=True)
            measure(volumes,"portrait")
            tap(volumes,"Home",48)
            bounds(page("Files"),"fixture-liquid.a22xtheme",64,enabled=True)
            tap(page("Files"),"Home")
            tap(page("Home"),"Apps")  # Home has no Settings key: Settings opens from its tile in Apps.
            tap(page("Applications"),"Settings")
            tap(page("Settings"),"Appearance")
            tap(page("Appearance"),"Theme")
            rotate("normal")
            themes=page("Theme")
            volumes=cached_after(lambda:tap(themes,"Add a theme from a file",48),"landscape")
            measure(volumes,"landscape")
            tap(volumes,"Home",48)
            tap(page("Files"),"fixture-liquid.a22xtheme")
            active(imports[0][1])
            assert (config/"themes/fixture-liquid.theme").is_file()
            snap("landscape-theme-imported")
            tap(page("Theme"),"Add a theme from a file",48)
            volumes=page("Storage volumes")
            bounds(volumes,"Home",48,enabled=True)
            tap(volumes,"Back",48)
            assert active(imports[0][1])
            snap("landscape-import-cancelled")
            return {"controls_lp":controls,"cached_rows_disabled_before_real_inventory":True,
                    "held_release_ignored_after_refresh":True,"replacement_volume_identity_invalidates_old_row":True,
                    "fresh_first_click_lists_files":True,"read_only_volume_status_preserved":True,
                    "import_cancel_returns_to_themes":True,"synthetic_theme_imported":True}

        if volume_picker:
            return verify_volume_picker()

        rotate("90")
        tap(page("Home"), "Apps")  # Home has no Settings key: Settings opens from its tile in Apps.
        tap(page("Applications"), "Settings")
        tap(page("Settings"), "Appearance")
        tap(page("Appearance"), "Theme")
        themes = page("Theme")
        portrait = {name: bounds(themes, name, 48) for name in ("Back", "Edit current theme", "Add a theme from a file")}
        # The editor has one entry: no unlabelled key repeats it in the header.
        assert find(themes, "Create theme") is None
        cards = [bounds(themes, name) for name in ("Daylight", "Graphite")]
        gap = cards[1][0] - cards[0][0] - cards[0][2]
        snap("portrait-gallery")
        tap(themes, "Graphite")
        active("Graphite")
        scroll(300, 410, 60)
        # Undo and the photo background fill their row symmetrically: equal
        # margins at the page's edges, and the theme cards' gap between them.
        undo, photo = bounds(themes, "Undo", 48), bounds(themes, "Background from a photo", 48)
        width = output()["rect"]["width"]
        assert undo[0] == cards[0][0] and undo[0] == width - photo[0] - photo[2], (undo, photo, width)
        assert photo[0] - undo[0] - undo[2] == gap and abs(undo[2] - photo[2]) <= 1, (undo, photo, gap)
        portrait["Undo"], portrait["Background from a photo"] = undo, photo
        snap("portrait-commands")
        tap(themes, "Undo", 48)
        active("Daylight")
        scroll(300, 410, -60)
        tap(themes, "Edit current theme", 48)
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
        warning = "Low contrast. Some text may be hard to read."
        wait_for(lambda: editor.get_description() == warning, "accessible contrast warning", session)
        snap("portrait-contrast-warning")
        click(18, 510)
        wait_for(lambda: not editor.get_description(), "contrast warning cleared on edit", session)
        tap(editor, "Name · My theme", 48)
        name_page = page("Theme name")
        name_entry = wait_for(lambda: find(name_page, "Name", Atspi.Role.ENTRY), "theme name entry", session)
        assert name_entry.get_editable_text_iface().set_text_contents("Mobile editor fixture")
        snap("portrait-name")
        tap(name_page, "Done")
        editor = page("Theme editor")
        tap(editor, "Tiles", 48)
        capture_preview("tiles")
        rotate("normal")
        editor = page("Theme editor")
        assert bounds(editor,"Tiles",48)[2] >= 48
        snap("landscape-tiles")
        scroll(30, 230, 60)
        corner = slider(editor,"Border width",3)
        tap(editor, "List", 48)
        snap("landscape-shape-controls")
        rotate("270")
        editor = page("Theme editor")
        scroll(30, 230, -80)
        capture_preview("list")
        # In a tile grid Terminal occupies the right column. In list mode its
        # label and glyph move to the left of the second full-width row.
        def terminal_pixels(name):
            with Image.open(result / (name + ".png")) as frame:
                w, h = frame.size
                assert (w, h) == (720, 1280), (w, h)
                area = frame.crop((2*196, 2*214, 2*276, 2*239)).convert("L")
                return sum(area.histogram()[:105])
        grid_ink = terminal_pixels("portrait-tiles")
        list_ink = terminal_pixels("portrait-list")
        assert grid_ink > 80 and list_ink < grid_ink // 4, (grid_ink, list_ink)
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
                "accessible_contrast_warning": warning,
                "terminal_grid_label_region_dark_pixels": {"tiles": grid_ink, "list": list_ink},
                "private_aero_format_import_and_remove": True}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--results", type=Path, required=True)
    parser.add_argument("--volume-picker", action="store_true", help="Run the delayed mobile Files volume regression")
    args = parser.parse_args()
    result = args.results.resolve()
    result.mkdir(parents=True, exist_ok=True)
    report = run(args.stage.resolve(), result, args.volume_picker)
    (result / "receipt.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report))


if __name__ == "__main__":
    main()
