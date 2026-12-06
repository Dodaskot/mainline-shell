#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify that the mobile layer submits native-sized pixels at fractional DPI."""
import argparse
from contextlib import ExitStack, closing
import json
import math
import os
from pathlib import Path
import re
import subprocess

from PIL import Image, ImageChops, ImageStat

from private_bus import start_private_test
from test_desktop_fractional_scale import ID, committed_buffers
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


def exercise(stage, artifacts, gpu, maximum_startup, maximum_live, theme, files_ink=None, settings_scale=False,
             panel_ink=None, home_ink=None, volumes_ink=False):
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell/settings.json"
    settings.parent.mkdir(parents=True)
    preferences = {"theme": theme, "language": 0, "glass_motion": False,
                   "effects": 2 if maximum_startup or maximum_live else 1}
    if settings_scale:
        preferences.update(glass_style=1, glass_dispersion=100)
    settings.write_text(json.dumps(preferences))
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_SESSION_PROFILE="mobile", MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if gpu else "0",
               MAINLINE_SHELL_PROFILE="1", WLR_HEADLESS_OUTPUTS="1",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    if maximum_startup or maximum_live or files_ink or settings_scale or panel_ink or home_ink or volumes_ink:
        import gi
        gi.require_version("Atspi", "2.0")
        from gi.repository import Atspi, GLib

    if maximum_startup or maximum_live or files_ink:
        if maximum_startup or maximum_live:
            env["A22X_GPU_PANES"] = "1"
        folder = Path(env["HOME"])
        if maximum_live or files_ink:
            folder /= "DPI folder"
            folder.mkdir()
        fixture = folder / ("Їжак Ω.txt" if files_ink else "Native scale.txt")
        fixture.write_text("Visible file on the native optical grid.\n")
    material = artifacts / "material.log"
    if files_ink or panel_ink or home_ink or volumes_ink or settings_scale:
        env.update(MAINLINE_MATERIAL_TRACE=str(material),
                   MAINLINE_MATERIAL_TEXT=files_ink or panel_ink or home_ink or "normal")
    if volumes_ink:
        home = runtime / "volume-picker-home"
        home.mkdir()
        env["HOME"] = str(home)
        (home / "VolumeProbe").write_text("The selected volume opened.\n")
    if home_ink:
        system_data = runtime / "empty-system-data"
        system_data.mkdir()
        env["XDG_DATA_DIRS"] = str(system_data)
        applications = Path(env["XDG_DATA_HOME"]) / "applications"
        applications.mkdir(parents=True)
        icon = runtime / "bands.svg"
        bands = ("#e80036", "#008a47")
        rectangles = "".join(f'<path fill="{bands[i % 2]}" d="M{x} 16h2v52h-2z"/>'
                             for i, x in enumerate(range(8, 76, 2)))
        icon.write_text(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 84 84">{rectangles}</svg>')
        launched = runtime / "bands-launched"
        (applications / "org.mainline.Bands.desktop").write_text(
            "[Desktop Entry]\nType=Application\nName=Bands fixture\n"
            f"Icon={icon}\nExec=/usr/bin/touch {launched}\n")
    trace = artifacts / "shell.log"
    phases = {}
    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                             env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*")
                                                       if p.is_socket()), None), "private Wayland", server)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=6)

        def resize(scale, mode, transform):
            run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", f"{mode[0]}x{mode[1]}@60Hz",
                "--scale", str(scale), "--transform", transform)

        def surface(log):
            layer = re.search(r'\.get_layer_surface\(new id zwlr_layer_surface_v1' + ID
                              + r', (wl_surface' + ID + r'), [^\n]+, "mainline-shell"\)', log)
            return layer[1] if layer else None

        def frames():
            log = trace.read_text(errors="replace")
            page = surface(log)
            return committed_buffers(log, page) if page else []

        def capture(name, wanted, ink=None, scale=1):
            path = artifacts / f"{name}.png"

            def painted():
                run("grim", "-o", "HEADLESS-1", path)
                with Image.open(path) as image:
                    if image.size != wanted:
                        return None
                    samples = {}
                    for label, box in (ink or {}).items():
                        bounds = tuple(round(value * scale) for value in box)
                        patch = image.crop(bounds).convert("L")
                        background = ImageStat.Stat(patch).median[0]
                        contrast = sum(count for level, count in enumerate(patch.histogram())
                                       if (background - level if theme == "daylight" else level - background) >= 32)
                        if contrast < max(8, patch.width * patch.height // 150):
                            return None
                        samples[label] = {"bounds": bounds, "contrast_pixels": contrast}
                    # Check the extent of the original light-background fixture.
                    # Dark themes can have a black background, so they depend on
                    # the visible ink at the expected controls instead.
                    w, h = image.size
                    if theme == "daylight" and not all(ImageStat.Stat(image.crop(
                        (x, y, x + w // 4, y + h // 4)).convert("L")).mean[0] > 45
                        for x in (0, 3 * w // 4) for y in (0, 3 * h // 4)):
                        return None
                    return {"size": image.size, "ink": samples}

            return wait_for(painted, f"painted {name}", shell)

        def bounds(node, insets):
            area = node.get_extents(Atspi.CoordType.WINDOW)
            left, top, right, bottom = insets
            return (area.x + left, area.y + top, area.x + area.width - right, area.y + area.height - bottom)

        def accessibility():
            Atspi.init()
            stack.callback(Atspi.exit)

            def child(parent, name):
                if parent is None:
                    return None
                parent.clear_cache()
                try:
                    return next((node for index in range(parent.get_child_count())
                                 if (node := parent.get_child_at_index(index)) and node.get_name() == name), None)
                except GLib.Error:
                    return None

            app = wait_for(lambda: child(Atspi.get_desktop(0), "Mainline Shell"), "Mainline accessibility", shell)

            def control(page, name):
                return child(child(app, page), name)

            return control

        def open_files():
            control = accessibility()
            files = wait_for(lambda: control("Home", "Files"), "Home Files button", shell)
            assert files.do_action(0)
            if maximum_live or files_ink:
                directory = wait_for(lambda: control("Files", folder.name), "DPI folder", shell)
                assert directory.do_action(0)

            def files_state():
                sort = control("Files", "Sort by")
                marker = control("Files", fixture.name)
                if sort is None or marker is None:
                    return None
                size = sort.get_extents(Atspi.CoordType.WINDOW)
                assert size.height == 48, size
                state = {"row": fixture.name, "sort_height_lp": size.height}
                if maximum_live or files_ink:
                    row = marker.get_extents(Atspi.CoordType.WINDOW)
                    state["ink_lp"] = {
                        "row": (row.x + 52, row.y + 8, min(row.x + 230, row.x + row.width), row.y + 37),
                        "sort": bounds(sort, (12, 12, 26, 12)),
                    }
                    if files_ink:
                        state["label_origin_lp"] = {"row": (row.x + 49, row.y + 6), "sort": (size.x + 10, size.y)}
                return state

            wait_for(files_state, "painted file row and toolbar", shell)
            return control, files_state

        def glass_frame(scale, logical, offset, name):
            rows = math.floor(logical[1] * scale)
            source = (round(scale * 120), math.floor(720 * scale), math.floor(1600 * scale))

            def presented():
                log = trace.read_text()
                assert "CPU material fallback" not in log
                log = log[offset:]
                for frame in re.finditer(r"shell-profile glass frame=(\d+) [^\n]* requested_rows=(\d+)[^\n]*", log):
                    if int(frame[2]) != rows:
                        continue
                    profile = re.search(r"canvas_scale=(\d+) helper_raster=(\d+)x(\d+)", frame[0])
                    if not profile or tuple(map(int, profile.groups())) != source:
                        continue
                    if re.search(r"shell-profile presented frame=" + frame[1] + r"\b", log[frame.end():]):
                        return {"painted_rows": rows, "frame": int(frame[1]), "source": list(source)}
                return None

            return wait_for(presented, f"{name} GPU glass presentation at {scale}×", shell)

        def verify_files_ink(scale, origins, offset):
            def painted():
                if not material.exists():
                    return None
                with material.open("rb") as stream:
                    stream.seek(offset)
                    recent = stream.read().decode(errors="replace")
                ink = {}
                for role, (x, y) in origins.items():
                    px, py = (math.floor(value * scale + .5) for value in (x, y))
                    prefix = rf"^mobile-files-foreground {px} {py} "
                    match = re.findall(prefix + rf"(\d+) (\d+) {scale:.4f} (normal|ceramic) ([a-f0-9]{{64}})$",
                                       recent, re.M)
                    if not match:
                        return None
                    width, height, style, digest = match[-1]
                    assert style == files_ink, (role, style, files_ink)
                    ink[role] = {"size_px": (int(width), int(height)), "material": style, "mask": digest}
                return ink

            return wait_for(painted, f"Files {files_ink} label masks at {scale}× for {origins}", shell)

        # Use odd logical extents to exercise the edge where configure sizes
        # round to the nearest pixel while the source canvas floors them.
        logical = (543, 1203) if maximum_startup else (360, 800) if home_ink or volumes_ink else (540, 1200)
        cold_scale = maximum_startup or (3.5 if home_ink else 1.25)
        cold_mode = tuple(math.floor(extent * cold_scale + .5) for extent in logical)
        resize(cold_scale, cold_mode, "normal")
        shell = stack.enter_context(process([stage / "bin/mainline-shell", "--shell"],
                                            dict(env, WAYLAND_DEBUG="client"), trace))
        cold_name = f"{round(cold_scale * 100)}-cold"
        cold = (cold_name, cold_scale, cold_mode, "normal", logical)
        steps = (cold,) if maximum_startup else (
            cold,
            ("150", 1.5, (810, 1800), "normal", (540, 1200)),
            ("150-90", 1.5, (810, 1800), "90", (1200, 540)),
            ("125-270", 1.25, (675, 1500), "270", (1200, 540)),
            ("200", 2, (1080, 2400), "normal", (540, 1200)),
            ("100", 1, (540, 1200), "normal", (540, 1200)),
        )
        if home_ink:
            steps = (cold, ("125", 1.25, (450, 1000), "normal", (360, 800)),
                     ("150-90", 1.5, (810, 1800), "90", (1200, 540)),
                     ("125-270", 1.25, (675, 1500), "270", (1200, 540)),
                     ("200", 2, (720, 1600), "normal", (360, 800)),
                     ("100", 1, (360, 800), "normal", (360, 800)),
                     ("275", 2.75, (990, 2200), "normal", (360, 800)),
                     ("350", 3.5, (1260, 2800), "normal", (360, 800)))

        def verify_mobile_search(control, page, name, scale, pixels, material_offset):
            node = wait_for(lambda: control(page, "Search applications"), f"{page} search", shell)
            area = node.get_extents(Atspi.CoordType.WINDOW)
            assert area.height == (56 if page == "Home" else 48), (page, area.height)
            x, y = (math.floor(value * scale + .5) for value in (area.x + 46, area.y))
            icon_x, icon_y = (math.floor(value * scale + .5)
                              for value in (area.x + 12, area.y + (area.height - 24) // 2))
            role = "mobile-home" if page == "Home" else "mobile-apps"
            samples = {"search": bounds(node, (46, 8, 24, 8))}
            favorite_icon = None
            if page == "Home":
                card = wait_for(lambda: control(page, "Files"), "Home Files favorite", shell)
                tile = card.get_extents(Atspi.CoordType.WINDOW)
                fx, fy = (math.floor(value * scale + .5) for value in (tile.x + 16, tile.y + 14))
                favorite_icon = rf"^{role}-symbol {fx} {fy} {round(44 * scale)} files (exact|vector)$"
                samples["favorite"] = (tile.x + 16, tile.y + tile.height - 86,
                                       tile.x + tile.width - 16, tile.y + tile.height - 14)

            def search_foreground():
                if not material.exists():
                    return None
                with material.open("rb") as stream:
                    stream.seek(material_offset)
                    recent = stream.read().decode(errors="replace")
                label = re.findall(rf"^{role}-foreground {x} {y} (\d+) (\d+) "
                                   rf"{scale:.4f} (normal|ceramic) ([a-f0-9]{{64}})$", recent, re.M)
                icon = re.search(rf"^{role}-symbol {icon_x} {icon_y} {round(24 * scale)} "
                                 r"search (exact|vector)$", recent, re.M)
                favorite = re.search(favorite_icon, recent, re.M) if favorite_icon else None
                if not label or not icon or (favorite_icon and not favorite):
                    return None
                width, height, style, digest = label[-1]
                assert style == home_ink, (style, home_ink)
                return {"origin_px": [x, y], "size_px": [int(width), int(height)],
                        "mask": digest, "artwork": icon[1], "search_height_lp": area.height,
                        "favorite_artwork": favorite[1] if favorite else None}

            ink = wait_for(search_foreground, f"{page} search ink at {scale}×", shell)
            ink["painted"] = capture(name, pixels, samples, scale)
            return ink

        files_state = None
        shade = None
        home = None
        for name, scale, mode, transform, logical in steps:
            offset = len(trace.read_text())
            material_offset = material.stat().st_size if material.exists() else 0
            start = 0
            if name != cold_name:
                start = len(frames())
                resize(scale, mode, transform)
            pixels = mode if transform == "normal" else mode[::-1]
            expected = {"shm": pixels, "buffer_scale": 1, "preferred_scale": round(scale * 120),
                        "destination": logical}
            phases[name] = wait_for(lambda: expected if expected in frames()[start:] else None,
                                    f"{name} native {expected}", shell)
            if settings_scale or volumes_ink:
                # The remaining scale changes happen with the chosen page open.
                break
            if home_ink:
                if home is None:
                    home = accessibility()
                phases[name]["search"] = verify_mobile_search(home, "Home", name, scale, pixels, material_offset)
                continue
            if panel_ink:
                if shade is None:
                    shade = accessibility()
                    offset = len(trace.read_text())
                    assert wait_for(lambda: shade("Home", "Panel"), "Home status bar Panel", shell).do_action(0)
                def settled_tabs():
                    controls = shade("Panel", "Controls")
                    area = controls.get_extents(Atspi.CoordType.WINDOW) if controls else None
                    # The 42 lp status bar and 60 lp heading are above the settled tabs.
                    return area if area and area.y == 102 and area.height == 48 else None

                area = wait_for(settled_tabs, "settled 48 lp shade Controls tab", shell)
                close_box, settings_box = (
                    wait_for(lambda: shade("Panel", label), f"shade {label} button", shell)
                    .get_extents(Atspi.CoordType.WINDOW)
                    for label in ("Close", "Settings")
                )
                icon_size = round(24 * scale)
                symbols = []
                for button, glyph in ((close_box, "close"), (settings_box, "tune")):
                    assert button.height == button.width == 48, (glyph, button.width, button.height)
                    icon_x = math.floor((button.x + 12) * scale + .5)
                    icon_y = math.floor((button.y + 12) * scale + .5)
                    symbols.append(f"mobile-panel-symbol {icon_x} {icon_y} {icon_size} {glyph} exact\n")
                # The selected tab insets its glass pill by 4 and its label by another 6.
                x, y = (math.floor(value * scale + .5) for value in (area.x + 10, area.y + 4))

                def tab_mask():
                    if not material.exists():
                        return None
                    with material.open("rb") as stream:
                        stream.seek(material_offset)
                        recent = stream.read().decode(errors="replace")
                    line = re.findall(rf"^mobile-panel-foreground {x} {y} (\d+) (\d+) "
                                      rf"{scale:.4f} (normal|ceramic) ([a-f0-9]{{64}})$", recent, re.M)
                    if not line:
                        return None
                    width, height, style, digest = line[-1]
                    assert style == panel_ink, (style, panel_ink)
                    if not all(symbol in recent for symbol in symbols):
                        return None
                    return {"origin_px": [x, y], "size_px": (int(width), int(height)), "material": style, "mask": digest,
                            "header_icons_px": icon_size}

                phases[name]["tab_mask"] = wait_for(tab_mask, f"shade label raster at {scale}×", shell)
                if gpu:
                    phases[name]["glass"] = glass_frame(scale, logical, offset, name)
                phases[name]["tab_height_lp"] = area.height
                # The active tab text is bright on the violet pill.
                phases[name]["painted"] = capture(name, pixels)
                with Image.open(artifacts / f"{name}.png") as image:
                    w, h = phases[name]["tab_mask"]["size_px"]
                    left, top = x + w // 4, y + h // 4
                    right, bottom = x + w * 3 // 4, y + h * 3 // 4
                    patch = image.crop((left, top, right, bottom)).convert("L")
                    assert sum(patch.histogram()[220:]) > 12, (name, "unpainted selected tab")
                continue
            if maximum_live or files_ink:
                if files_state is None:
                    control, files_state = open_files()
                phases[name]["files"] = wait_for(files_state, "same Files folder after output change", shell)
                if maximum_live:
                    phases[name]["maximum"] = glass_frame(scale, logical, offset, name)
                if files_ink:
                    if gpu:
                        phases[name]["glass"] = glass_frame(scale, logical, offset, name)
                    phases[name]["label_masks"] = verify_files_ink(
                        scale, phases[name]["files"]["label_origin_lp"], material_offset)
                phases[name]["painted"] = capture(name, pixels, phases[name]["files"]["ink_lp"], scale)
            else:
                capture(name, pixels)

        if volumes_ink:
            control = accessibility()

            def widget(page, label):
                while GLib.MainContext.default().iteration(False):
                    pass
                return control(page, label)

            def activate(page, label):
                def enabled():
                    node = widget(page, label)
                    return node if node and node.get_state_set().contains(Atspi.StateType.SENSITIVE) else None
                button = wait_for(enabled, f"{page} {label}", shell)
                assert button.do_action(0)

            activate("Home", "Files")
            wait_for(lambda: re.search(r"\[recovery-ui:files-list\] exit=0[^\n]*\n[\s\S]*?"
                                      r"shell-profile presented frame=", trace.read_text(errors="replace")),
                     "Files list completed and presented", shell)
            activate("Files", "Folder actions")
            activate("Files", "Volumes")
            page = "Storage volumes"
            phases = {}
            for name, scale, size, transform in (
                ("125", 1.25, (360, 800), "normal"), ("150-90", 1.5, (800, 360), "90"),
                ("100-270", 1., (800, 360), "270"), ("200", 2., (360, 800), "normal"),
                ("350", 3.5, (360, 800), "normal"), ("125-return", 1.25, (360, 800), "normal"),
            ):
                offset = material.stat().st_size if name != "125" and material.exists() else 0
                first = len(frames())
                pixels = tuple(round(axis * scale) for axis in size)
                mode = pixels if transform == "normal" else pixels[::-1]
                resize(scale, mode, transform)
                expected = {"shm": pixels, "buffer_scale": 1, "preferred_scale": round(scale * 120),
                            "destination": size}
                if name != "125":
                    wait_for(lambda: expected in frames()[first:], f"{name} volume picker buffer", shell)

                def geometry():
                    nodes = [widget(page, label) for label in ("Home", "Linux filesystem", "Refresh volumes")]
                    if not all(node and node.get_state_set().contains(Atspi.StateType.SENSITIVE) for node in nodes):
                        return None
                    boxes = [(area.x, area.y, area.width, area.height) for node in nodes
                             for area in [node.get_extents(Atspi.CoordType.WINDOW)]]
                    home, root = boxes[:2]
                    wide = size[0] > size[1]
                    if (home[1] == root[1]) != wide or boxes[2][0] + boxes[2][2] > size[0]:
                        return None
                    return boxes if all(h == 48 and w >= 48 and x+w <= size[0] and y+h <= size[1]
                                        for x, y, w, h in boxes) else None

                boxes = wait_for(geometry, f"{name} picker geometry", shell)
                x, y, _, _ = boxes[0]
                regions = {"volume": (x+44, y+5, x+108, y+23),
                           "drive": (x+10, y+12, x+34, y+36)}
                pixels_seen = capture(f"volumes-{name}", pixels, regions, scale)
                raster_x, raster_y = (math.floor(axis * scale + .5) for axis in (x+44, y+2))
                icon_x, icon_y = (math.floor(axis * scale + .5) for axis in (x+10, y+12))
                recent = material.read_bytes()[offset:].decode() if material.exists() else ""
                label = re.findall(rf"^mobile-volumes-foreground {raster_x} {raster_y} \d+ \d+ "
                                   rf"{scale:.4f} normal ([a-f0-9]{{64}})$", recent, re.M)
                icon = re.findall(rf"^mobile-volumes-symbol {icon_x} {icon_y} {round(24 * scale)} "
                                  r"storage (exact|vector)$", recent, re.M)
                phases[name] = {**expected, "controls_lp": boxes, "painted": pixels_seen,
                                "label_mask": label[-1] if label else None, "drive": icon[-1] if icon else None}

            x, y, w, h = phases["125-return"]["controls_lp"][0]
            pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
            enter = trace.stat().st_size
            pointer.send(f"move {x + w // 2} {y + h // 2} 360 800")
            wait_for(lambda: re.search(rb"wl_pointer[#@]\d+\.enter\(", trace.read_bytes()[enter:]),
                     "pointer entered the restored volume picker", shell)
            end = trace.stat().st_size
            pointer.send("press")
            pointer.send("release")
            wait_for(lambda: re.search(rb"\[recovery-ui:files-list\] exit=0[^\n]*\n[\s\S]*?"
                                      rb"shell-profile presented frame=", trace.read_bytes()[end:]),
                     "selected Home volume listed and presented", shell)

            def painted_file():
                path = artifacts / "volumes-opened-home.png"
                crop_path = artifacts / "volumes-opened-file.png"
                run("grim", "-o", "HEADLESS-1", path)
                with Image.open(path) as frame:
                    frame.crop((45, 245, 420, 355)).save(crop_path)
                words = run("tesseract", crop_path, "stdout", "-l", "eng", "--psm", "6").decode()
                return "VolumeProbe" if "volumeprobe" in words.casefold().split() else None

            opened = wait_for(painted_file, "visible file from selected Home volume", shell)
            (artifacts / "receipt.json").write_text(json.dumps({"scales": phases, "opened_file": opened}, indent=2) + "\n")
            assert all(row["label_mask"] and row["drive"] for row in phases.values()), phases
            assert phases["125"]["label_mask"] == phases["125-return"]["label_mask"]
            return

        if settings_scale:
            control = accessibility()
            assert wait_for(lambda: control("Home", "Apps"), "Home Apps button", shell).do_action(0)
            assert wait_for(lambda: control("Applications", "Settings"), "Settings application", shell).do_action(0)
            categories = ("Connections", "Screen", "Sound", "Appearance", "Input and navigation", "System and session")
            pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
            phases = {}

            def widget(label):
                node = control("Settings", label)
                if node is None or not node.get_state_set().contains(Atspi.StateType.SHOWING):
                    return None
                area = node.get_extents(Atspi.CoordType.WINDOW)
                return (area.x, area.y, area.width, area.height) if area.width > 0 and area.height > 0 else None

            def settings_cards(logical):
                rows = {name: widget(name) for name in (*categories, "Back", "Search settings")}
                if not all(rows.values()):
                    return None
                if len({rows[name][0] for name in categories}) != (2 if logical[0] > logical[1] else 1):
                    return None
                if not all(x >= 0 and y >= 0 and x + w <= logical[0] and y + h <= logical[1]
                           for x, y, w, h in rows.values()):
                    return None
                assert all(rows[name][3] == 64 for name in categories), rows
                assert rows["Back"][2:] == (48, 48) and rows["Search settings"][3] == 48, rows
                return rows

            def tap(label, logical):
                x, y, w, h = wait_for(lambda: widget(label), f"visible Settings control {label}", shell)
                pointer.send(f"move {x + w // 2} {y + h // 2} {logical[0]} {logical[1]}")
                pointer.send("press")
                pointer.send("release")
                pointer.send(f"move 4 4 {logical[0]} {logical[1]}")

            def settings_view(label, scale, mode, transform, logical):
                offset = len(trace.read_text())
                start = len(frames())
                resize(scale, mode, transform)
                pixels = mode if transform == "normal" else mode[::-1]
                expected = {"shm": pixels, "buffer_scale": 1, "preferred_scale": round(scale * 120),
                            "destination": logical}
                wait_for(lambda: expected if expected in frames()[start:] else None,
                         f"{label} native Settings buffer", shell)
                if gpu:
                    expected["glass"] = glass_frame(scale, logical, offset, label)
                return expected

            settings_steps = (*steps[1:-1], ("125-portrait", 1.25, (675, 1500), "normal", (540, 1200)), steps[-1])
            for name, scale, mode, transform, logical in settings_steps:
                phase = settings_view(name, scale, mode, transform, logical)
                rows = wait_for(lambda: settings_cards(logical), "Settings cards reflowed at fixed logical height", shell)
                ink = {}
                for category in ("Connections", "Appearance"):
                    x, y, w, h = rows[category]
                    ink[category] = (x + 54, y + 18, x + min(w - 43, 220), y + h - 18)
                phase["controls_lp"] = rows
                phase["painted"] = capture("settings-" + name, phase["shm"], ink, scale)
                phases[name] = phase

            def query():
                entry = control("Settings", "Search settings")
                return Atspi.Text.get_text(entry, 0, -1) if entry else None

            def painted_query(label, pixels, scale, expected):
                def read():
                    field_box = widget("Search settings")
                    if field_box is None:
                        return None
                    capture(label, pixels)
                    x, y, _, h = field_box
                    crop = tuple(round(extent * scale) for extent in (x + 43, y + 8, x + 96, y + h - 8))
                    ink = artifacts / f"{label}-query.png"
                    with Image.open(artifacts / f"{label}.png") as frame:
                        field = frame.crop(crop).convert("L")
                        field.resize((field.width * 3, field.height * 3), Image.Resampling.LANCZOS).save(ink)
                    text = subprocess.check_output(
                        ["tesseract", ink, "stdout", "--psm", "7", "-c", "tessedit_char_whitelist=bl"],
                        stderr=subprocess.DEVNULL, env=dict(env, OMP_THREAD_LIMIT="1"), text=True, timeout=5)
                    return text.strip() == expected

                wait_for(read, f"same painted Settings query {expected}", shell)

            tap("Search settings", (540, 1200))
            tap("b", (540, 1200))
            wait_for(lambda: query() == "b" and widget("Bluetooth"), "actual portrait Settings search", shell)
            painted_query("settings-search-portrait-100", (540, 1200), 1, "b")
            phase = settings_view("live search", 1.25, (675, 1500), "90", (1200, 540))
            enter = wait_for(lambda: widget("Enter"), "keyboard stayed visible after rotating", shell)
            search = wait_for(lambda: widget("Search settings"), "search field reflowed next to keyboard", shell)
            assert query() == "b" and enter[3] == search[3] == 48 and enter[0] >= search[0] + search[2]
            tap("l", (1200, 540))
            wait_for(lambda: query() == "bl" and widget("Bluetooth"), "search input still working at 125%", shell)
            painted_query("settings-search-landscape-125", phase["shm"], 1.25, "bl")
            tap("Enter", (1200, 540))
            wait_for(lambda: widget("Enter") is None and query() == "bl", "keyboard dismissed, search kept", shell)
            tap("Clear search", (1200, 540))
            wait_for(lambda: query() == "" and settings_cards((1200, 540)), "Settings categories restored", shell)
            phase.update({"preserved_query": "bl", "search_with_keyboard_lp": search, "enter_lp": enter,
                          "keyboard_closed": True, "cleared": True})
            phases["live-search"] = phase
            capture("settings-search-returned", phase["shm"])
            portrait = settings_view("glass controls", 1, (540, 1200), "normal", (540, 1200))
            tap("Appearance", (540, 1200))
            light = wait_for(lambda: control("Appearance", "Glass"), "Appearance glass settings", shell)
            assert light.do_action(0)
            for label in ("Light direction", "Light height", "Light strength"):
                wait_for(lambda: control("Glass", label), f"mobile {label} control", shell)
            assert all(control("Glass", label) is None for label in ("Rainbow", "Rainbow amount"))
            refraction = wait_for(lambda: control("Glass", "Refraction"), "mobile refraction switch", shell)
            assert refraction.do_action(0)
            def refraction_disabled():
                saved = json.loads(settings.read_text())
                return saved if saved.get("glass_refraction") is False and saved.get("glass_mirror") is True else None
            wait_for(refraction_disabled, "mobile refraction saved independently", shell)
            reflection = wait_for(lambda: control("Glass", "Reflection on the glass"), "mobile reflection switch", shell)
            assert reflection.do_action(0)
            def reflection_disabled():
                saved = json.loads(settings.read_text())
                return saved if saved.get("glass_mirror") is False else None
            saved = wait_for(reflection_disabled, "mobile reflection preference saved", shell)
            assert {"glass_style", "glass_dispersion"}.isdisjoint(saved)
            assert saved["glass_refraction"] is False
            portrait.update({"retired_rainbow": True, "reflection_saved": saved["glass_mirror"],
                             "refraction_saved": saved["glass_refraction"]})
            capture("settings-light-and-glass", portrait["shm"])
            maximum = wait_for(lambda: control("Glass", "Maximum"), "maximum material before shape previews", shell)
            assert maximum.do_action(0)
            wait_for(lambda: json.loads(settings.read_text()).get("effects") == 2, "Maximum saved", shell)
            def lens_shape(label, name):
                node = control("Glass", label)
                return (node and node.get_state_set().contains(Atspi.StateType.CHECKED)
                        and json.loads(settings.read_text()).get("app_icon_shape") == f"app-lens-{name}")
            if not control("Glass", "Square"):
                pointer.send("move 270 800 540 1200")
                pointer.send("scroll 6")
            for label, name in (("Square", "square"), ("Circle", "circle"),
                                ("Symbol only", "symbol"), ("Continuous corners", "continuous")):
                choice = wait_for(lambda: control("Glass", label), f"{label} shape control", shell)
                assert choice.get_role() == Atspi.Role.RADIO_BUTTON and choice.do_action(0)
                wait_for(lambda: lens_shape(label, name), f"{label} selected and saved", shell)
            portrait["app_icon_shapes"] = ["square", "circle", "symbol", "continuous"]
            if gpu:
                for shape in ("square", "circle", "continuous"):
                    wait_for(lambda: re.search(rf"app-lens-{shape} \d+ \d+ masked GG", material.read_text()),
                             f"{shape} submitted to the shared shader", shell)
                assert "app-lens-symbol" not in material.read_text()
            capture("settings-app-icon-shapes", portrait["shm"])
            phases["glass-controls"] = portrait
            (artifacts / "receipt.json").write_text(json.dumps(phases, indent=2) + "\n")
            return

        if home_ink:
            material_offset = material.stat().st_size
            assert wait_for(lambda: home("Home", "Search applications"), "Home search button", shell).do_action(0)
            assert wait_for(lambda: home("Applications", "b"), "Apps on-screen keyboard", shell).do_action(0)
            wait_for(lambda: home("Applications", "Browser") and not home("Applications", "Terminal"),
                     "filtered app results", shell)
            card = wait_for(lambda: home("Applications", "Bands fixture"), "external XDG search result", shell)
            phases["apps-350"] = verify_mobile_search(home, "Applications", "apps-350", 3.5, (1260, 2800), material_offset)
            area = card.get_extents(Atspi.CoordType.WINDOW)
            row = area.height == 48
            glyph = 24 if row else 36
            icon_x, icon_y = (16, (area.height - 24) // 2) if row else ((area.width - glyph) // 2, 17)
            x, y = (math.floor(value * 3.5 + .5) for value in (area.x + icon_x, area.y + icon_y))
            physical = round(glyph * 3.5)
            crop = (x, y, x + physical, y + physical)
            with Image.open(artifacts / "apps-350.png") as screen:
                sample = screen.crop(crop).convert("RGB")
            sample.save(artifacts / "apps-xdg-350.png")
            red, green = [(int(value[1:3], 16), int(value[3:5], 16), int(value[5:7], 16)) for value in bands]
            stride = physical // 42
            left, right = 4 * stride, 38 * stride
            top, bottom = 10 * stride, 32 * stride
            sharp = sum(sample.getpixel((col, py)) == (red, green)[((col - left) // stride) % 2]
                        for py in range(top, bottom) for col in range(left, right))
            total = (right - left) * (bottom - top)
            (artifacts / "xdg-350.json").write_text(json.dumps({"crop": crop, "exact_pixels": sharp,
                                                              "sampled_pixels": total}, indent=2) + "\n")
            assert sharp >= total * .95, (sharp, total)
            assert f"mobile-apps-symbol {x} {y} {physical} app-icon xdg\n" in material.read_text()
            assert card.do_action(0)
            wait_for(launched.exists, "Gio launched the selected .desktop entry", shell)
            assert wait_for(lambda: home("Applications", "Home"), "Apps Home key", shell).do_action(0)
            wait_for(lambda: home("Home", "Edit favorites"), "Home restored from Apps", shell)
            (artifacts / "receipt.json").write_text(json.dumps(phases, indent=2) + "\n")
            return

        if panel_ink:
            assert wait_for(lambda: shade("Panel", "Notifications"), "Notifications tab", shell).do_action(0)
            wait_for(lambda: shade("Panel", "History"), "Notifications actions", shell)
            assert wait_for(lambda: shade("Panel", "Controls"), "Controls tab after Notifications", shell).do_action(0)
            wait_for(lambda: shade("Panel", "Brightness"), "Controls restored", shell)
            assert wait_for(lambda: shade("Panel", "Close"), "shade Close button", shell).do_action(0)
            wait_for(lambda: shade("Home", "Panel"), "Home restored after closing shade", shell)
            (artifacts / "receipt.json").write_text(json.dumps(phases, indent=2) + "\n")
            return

        if files_ink:
            (artifacts / "receipt.json").write_text(json.dumps(phases, indent=2) + "\n")
            return

        if maximum_live:
            panel = wait_for(lambda: control("Files", "Panel"), "Files status bar Panel", shell)
            assert panel.do_action(0)
            close = wait_for(lambda: control("Panel", "Close"), "Panel over Files", shell)
            capture("panel-100", (540, 1200), {"close": bounds(close, (8, 8, 8, 8))})
            offset = len(trace.read_text())
            resize(1.25, (675, 1500), "normal")
            panel_frame = glass_frame(1.25, (540, 1200), offset, "rescaled Panel")
            close = wait_for(lambda: control("Panel", "Close"), "Panel still open at 125%", shell)
            capture("panel-125", (675, 1500), {"close": bounds(close, (8, 8, 8, 8))}, 1.25)
            offset = len(trace.read_text())
            assert close.do_action(0)
            phases["panel"] = {"maximum": panel_frame, "files_after_close": wait_for(
                files_state, "same Files folder after closing the rescaled Panel", shell)}
            glass_frame(1.25, (540, 1200), offset, "Files after Panel")
            returned = capture("files-after-panel", (675, 1500), phases["panel"]["files_after_close"]["ink_lp"], 1.25)
            regions = {}
            with Image.open(artifacts / f"{cold_name}.png") as first, Image.open(artifacts / "files-after-panel.png") as last:
                for label, sample in returned["ink"].items():
                    bounds_px = sample["bounds"]
                    assert bounds_px == phases[cold_name]["painted"]["ink"][label]["bounds"]
                    diff = ImageChops.difference(first.crop(bounds_px).convert("RGB"), last.crop(bounds_px).convert("RGB"))
                    regions[label] = diff.getbbox()
            phases["125-roundtrip-difference-bounds"] = regions
            phases["theme"] = theme
            phases["shell_pid"] = shell.pid
            (artifacts / "receipt.json").write_text(json.dumps(phases, indent=2) + "\n")
            assert not any(regions.values()), ("Files ink changed after the 125% round trip", regions)
            return

        if maximum_startup:
            rows = math.floor(logical[1] * cold_scale)

            def optical_frame():
                log = trace.read_text()
                assert "CPU material fallback" not in log
                pane = re.search(r"gg-panes count=[1-9]\d* unit=(\d+\.\d+)", log)
                frame = re.search(r"shell-profile glass frame=[^\n]+ requested_rows=(\d+)", log)
                return {"painted_rows": int(frame[1]), "canvas_scale": float(pane[1])} if pane and frame else None

            phases["maximum"] = wait_for(optical_frame, "Maximum panes and helper rows", shell)
            capture("maximum-home", cold_mode)
            (artifacts / "receipt.json").write_text(json.dumps(phases, indent=2) + "\n")
            assert phases["maximum"] == {"painted_rows": rows, "canvas_scale": cold_scale}, phases

            offset = len(trace.read_text())
            _, files_state = open_files()
            wait_for(lambda: "shell-profile glass frame=" in trace.read_text()[offset:],
                     "Maximum frame on Files", shell)
            capture("maximum-files", cold_mode)
            phases["maximum-files"] = files_state()
            (artifacts / "receipt.json").write_text(json.dumps(phases, indent=2) + "\n")
            return

        resize(1.25, (675, 1500), "normal")
        client = stack.enter_context(process(["foot", "--title", "Mobile DPI fixture", "/bin/sh"], env,
                                              artifacts / "foot.log"))
        def strip(numerator, pixels, start=0):
            return next((frame for frame in reversed(frames()[start:])
                         if frame["preferred_scale"] == numerator and frame["shm"] == pixels
                         and frame["buffer_scale"] == 1 and frame["destination"]
                         and frame["destination"][0] == 540 and 0 < frame["destination"][1] < 1200), None)

        dock = wait_for(lambda: strip(150, (675, 1500)), "the fractional dock strip over Foot", shell)
        assert client.poll() is None
        run("grim", "-o", "HEADLESS-1", artifacts / "125-strip.png")
        start = len(frames())
        resize(1.5, (810, 1800), "normal")
        resized_dock = wait_for(lambda: strip(180, (810, 1800), start), "rescaled dock while Foot is open", shell)
        assert dock["destination"] == resized_dock["destination"]
        run("grim", "-o", "HEADLESS-1", artifacts / "150-strip.png")
        # Home is one 56 lp slot to the left of the single running app.
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        start = len(frames())
        traffic = trace.read_text()
        enter = re.compile(r"wl_pointer" + ID + r"\.enter\(\d+, " + re.escape(surface(traffic)) + r",")
        offset = len(traffic)
        pointer.send("move 214 1156 540 1200")
        wait_for(lambda: enter.search(trace.read_text()[offset:]), "pointer on the resized dock", shell)
        pointer.send("press")
        pointer.send("release")
        full = phases["150"]
        wait_for(lambda: full if full in frames()[start:] else None, "Home after clicking the strip", shell)
        capture("150-home-from-strip", (810, 1800))
        phases["125-strip"] = dock
        phases["150-strip"] = resized_dock
        if gpu:
            log = trace.read_text()
            assert "shell-profile glass frame=" in log and "CPU material fallback" not in log
    (artifacts / "receipt.json").write_text(json.dumps(phases, indent=2) + "\n")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--gpu", action="store_true", help="use the staged glass helper")
    grouping = parser.add_mutually_exclusive_group()
    grouping.add_argument("--maximum-startup", type=float, choices=(1., 1.25, 1.5, 2.),
                        help="also require native Maximum helper input at a fresh output scale")
    grouping.add_argument("--maximum-live", action="store_true", help="keep Files open across live GPU raster changes")
    grouping.add_argument("--files-ink", choices=("normal", "ceramic"),
                          help="verify Mobile Files foreground masks and painted text across output changes")
    grouping.add_argument("--settings-scale", action="store_true",
                          help="keep Mobile Settings and its search keyboard open across scale changes")
    grouping.add_argument("--panel-ink", choices=("normal", "ceramic"),
                          help="verify the open mobile shade's label masks across output changes")
    grouping.add_argument("--home-ink", choices=("normal", "ceramic"),
                          help="verify Home and Applications search at final density, including 275/350 percent")
    grouping.add_argument("--volumes-ink", action="store_true",
                          help="keep the mobile volume picker open and verify its text and drive artwork at final DPI")
    parser.add_argument("--theme", choices=("daylight", "aurora", "graphite", "amoled"), default="daylight")
    args = parser.parse_args()
    if args.theme != "daylight" and not args.maximum_live:
        parser.error("--theme requires --maximum-live")
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.gpu or args.maximum_live or bool(args.maximum_startup),
             args.maximum_startup, args.maximum_live, args.theme, args.files_ink, args.settings_scale,
             args.panel_ink, args.home_ink, args.volumes_ink)
