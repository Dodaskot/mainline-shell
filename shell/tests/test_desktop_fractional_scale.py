#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Measure CSD SHM buffers and logical accessibility geometry on mixed-DPI outputs."""
import argparse
from contextlib import ExitStack, closing
import hashlib
import json
import os
from pathlib import Path
import re
from statistics import median
import subprocess

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


LEFT, RIGHT = "HEADLESS-2", "HEADLESS-1"
FILES = "org.dodaskot.MainlineShell.Files"
SIZE = (833, 702)
ID = r"[#@][0-9]+"
GRID_NAMES = ("Marker.txt", "Row 00-їä.txt")


def files_table_masks(path, window, output, headings_only=False):
    # Native 200% crops in the fixed 833×702 lp test window. The row
    # crops avoid separators, scrollbar and any neighboring columns.
    headings = {
        "header-name": (553, 432, 629, 467),
        "header-modified": (1201, 432, 1320, 467),
        "header-size": (1432, 432, 1500, 467),
    }
    cells = {
        "row-modified": (1200, 502, 1417, 538),
        "row-size": (1430, 502, 1520, 538),
        "row-type": (502, 497, 551, 542),
        "row-actions": (1527, 503, 1580, 539),
    }
    regions = headings if headings_only else headings | cells
    return foreground_masks(path, window, output, regions)


def foreground_samples(path, window, output, regions, light_ink=False, coverage=0.5, local_background=False,
                       output_scale=2):
    from PIL import Image

    x, y = (round(output_scale * (window[axis] - output[axis])) for axis in ("x", "y"))
    masks = {}
    with Image.open(path) as frame:
        for label, (left, top, right, bottom) in regions.items():
            crop = frame.crop((x + left, y + top, x + right, y + bottom)).convert("L")
            ink = crop.tobytes()
            if light_ink:
                ink = bytes(255 - value for value in ink)
            if local_background:
                # The margins beside the label let us remove the glass's horizontal
                # gradient before comparing glyph coverage between two live frames.
                contrast = []
                for start in range(0, len(ink), crop.width):
                    row = ink[start:start + crop.width]
                    first, last = median(row[:2]), median(row[-2:])
                    contrast.extend(first + (last-first) * i / (crop.width-1) - value
                                    for i, value in enumerate(row))
                threshold = max(contrast) * coverage
                mask = bytes(value > threshold for value in contrast)
            else:
                solid = min(ink)
                threshold = solid + (1 - coverage) * (median(ink) - solid)
                mask = bytes(value < threshold for value in ink)
            count = sum(mask)
            minimum = 3 if label == "grid-actions" else 11
            assert count >= minimum, (label, "no painted foreground", path)
            masks[label] = mask
    return masks


def foreground_masks(path, window, output, regions, light_ink=False, coverage=0.5):
    samples = foreground_samples(path, window, output, regions, light_ink, coverage)
    return {name: {"ink_pixels": sum(mask), "sha256": hashlib.sha256(mask).hexdigest()}
            for name, mask in samples.items()}


def dialog_caret_columns(before, after, window, output, field):
    from PIL import Image, ImageChops

    x, y, w, h = field
    left = 2 * (window["x"] - output["x"] + x)
    top = 2 * (window["y"] - output["y"] + y)
    box = (left, top, left + 2*w, top + 2*h)
    with Image.open(before) as first, Image.open(after) as second:
        delta = ImageChops.difference(first.crop(box).convert("L"), second.crop(box).convert("L"))
    ink = delta.tobytes()
    return [column for column in range(delta.width) if sum(value >= 12 for value in ink[column::delta.width]) >= 25]


def committed_buffers(trace, surface=None):
    if surface is None:
        toplevel = re.search(r"\.get_xdg_surface\(new id xdg_surface" + ID + r", (wl_surface" + ID + r")\)", trace)
        if not toplevel:
            return []
        surface = toplevel[1]
    surface = re.escape(surface)
    viewport_created = re.search(r"\.get_viewport\(new id (wp_viewport" + ID + r"), " + surface + r"\)", trace)
    viewport = re.escape(viewport_created[1]) if viewport_created else r"wp_viewport_that_does_not_exist"
    fractional_created = re.search(r"\.get_fractional_scale\(new id (wp_fractional_scale_v1" + ID
                                   + r"), " + surface + r"\)", trace)
    fractional = re.escape(fractional_created[1]) if fractional_created else r"wp_fractional_scale_that_does_not_exist"
    create = re.compile(r"\.create_buffer\(new id (wl_buffer" + ID + r"), [0-9]+, ([0-9]+), ([0-9]+),")
    attach = re.compile(surface + r"\.attach\((wl_buffer" + ID + r"), 0, 0\)")
    buffer_scale = re.compile(surface + r"\.set_buffer_scale\(([0-9]+)\)")
    destination = re.compile(viewport + r"\.set_destination\(([0-9]+), ([0-9]+)\)")
    preferred = re.compile(fractional + r"\.preferred_scale\(([0-9]+)\)")
    buffers = {}
    frames = []
    pending = None
    scale = 1
    numerator = None
    logical = None
    for line in trace.splitlines():
        if match := create.search(line):
            buffers[match[1]] = tuple(map(int, match.groups()[1:]))
        elif match := attach.search(line):
            pending = buffers.get(match[1])
        elif match := buffer_scale.search(line):
            scale = int(match[1])
        elif match := destination.search(line):
            logical = tuple(map(int, match.groups()))
        elif match := preferred.search(line):
            numerator = int(match[1])
        elif pending and re.search(surface + r"\.commit\(\)", line):
            frames.append({"shm": pending, "buffer_scale": scale, "preferred_scale": numerator,
                           "destination": logical})
            pending = None
    return frames


def exercise(stage, artifacts, helper, fallback, toolbar_ink=False, toolbar_reference=None, ceramic=False,
             theme="daylight"):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = Path(os.environ["HOME"])
    (home / "Downloads").mkdir()
    (home / "Downloads" / "Scale check.txt").write_text("Fractional-scale fixture.\n")
    if toolbar_ink or toolbar_reference:
        nested = home / "Downloads" / "By name" / "Папка"
        nested.mkdir(parents=True)
        marker = nested / "Marker.txt"
        marker.write_bytes(b"a" * 314)
        fixture_timestamp = 1773500966
        os.utime(marker, (fixture_timestamp, fixture_timestamp))
        for index in range(24):
            name = GRID_NAMES[1] if index == 0 else f"Row {index:02}.txt"
            (nested / name).touch()
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    (config / "settings.json").write_text(json.dumps({
        "theme": theme, "language": 0, "animation": 5, "glass_motion": False,
    }))
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if helper else "0",
               WLR_HEADLESS_OUTPUTS="2", GDK_BACKEND="wayland", GTK_USE_PORTAL="0")
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus",
                    "--object-path", "/org/a11y/bus", "--method", "org.freedesktop.DBus.Properties.Set",
                    "org.a11y.Status", "IsEnabled", "<true>"], env=env, capture_output=True, check=True, timeout=4)
    Atspi.init()
    root = Atspi.get_desktop(0)
    result = {"helper": helper, "fallback": fallback, "theme": theme, "outputs": [], "phases": {}}
    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"], env,
                                              artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland", server)

        def run(*cmd):
            return subprocess.check_output(cmd, env=env, timeout=5)

        if toolbar_reference:
            left_scale, right_scale, right_mode, right_x = "2", "2", "2560x1920", "1280"
        elif toolbar_ink:
            left_scale, right_scale, right_mode, right_x = "1", "1.25", "2560x1920", "2560"
        else:
            left_scale, right_scale, right_mode, right_x = "1.5", "1.25", "1920x1080", "1706"
        run("wlr-randr", "--output", LEFT, "--custom-mode", "2560x1440@60Hz", "--scale", left_scale, "--pos", "0,0",
            "--output", RIGHT, "--custom-mode", right_mode + "@60Hz", "--scale", right_scale, "--transform", "90",
            "--pos", f"{right_x},0")
        control = lib / "mainline-desktop-control"
        run(control, "focus-output", RIGHT if toolbar_reference else LEFT)
        trace = artifacts / "files-wayland.log"
        material_trace = artifacts / "files-material.log"
        if toolbar_ink or toolbar_reference:
            env["MAINLINE_MATERIAL_TRACE"] = str(material_trace)
            env["MAINLINE_MATERIAL_TEXT"] = "ceramic" if ceramic else "normal"
        files = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "files"],
                                            dict(env, MAINLINE_SHELL_SIZE="833x702", WAYLAND_DEBUG="client",
                                                 MAINLINE_SHELL_PROFILE="1"), trace))
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def state():
            return json.loads(run(control, "state"))

        def window(output):
            return next((entry for entry in state()["windows"]
                         if entry["app"] == FILES and entry["output"] == output and
                         (entry["rect"]["width"], entry["rect"]["height"]) == SIZE), None)

        def page(name="Files"):
            while GLib.MainContext.default().iteration(False):
                pass
            root.clear_cache()
            for n in range(root.get_child_count()):
                application = root.get_child_at_index(n)
                for frame in range(application.get_child_count()):
                    window = application.get_child_at_index(frame)
                    if window and window.get_name() == name:
                        window.clear_cache()
                        return window
            return None

        def node(name, frame="Files"):
            window = page(frame)
            if not window:
                return None
            matches = []
            for index in range(window.get_child_count()):
                try:
                    child = window.get_child_at_index(index)
                    if child and child.get_name() == name:
                        box = child.get_extents(Atspi.CoordType.WINDOW)
                        if box.width > 0 and box.height > 0:
                            matches.append((child, [box.x, box.y, box.width, box.height]))
                except GLib.Error as error:
                    if "/org/a11y/atspi/accessible/" in error.message and "does not exist" in error.message:
                        # The renderer retired a child while this poll was reading it. Retry the tree.
                        return None
                    raise
            return min(matches, key=lambda match: match[1][0], default=None)

        def item(name):
            entry = node(name)
            return entry[1] if entry else None

        def folder(path):
            window = page()
            return window and window.get_description() == path

        def place_pointer(box, actual):
            x, y = box[0] + box[2] // 2, box[1] + box[3] // 2
            outputs = [entry["rect"] for entry in state()["outputs"] if entry["active"]]
            width = max(r["x"] + r["width"] for r in outputs)
            height = max(r["y"] + r["height"] for r in outputs)
            pointer.send(f"move {actual['x'] + x} {actual['y'] + y} {width} {height}")

        def click(box, actual, clicks=1):
            place_pointer(box, actual)
            for _ in range(clicks):
                pointer.send("press")
                pointer.send("release")

        def toolbar_samples(nested=False):
            ink, frame = {}, {}
            for line in material_trace.read_text().splitlines():
                if fields := re.fullmatch(r"files-foreground ([^ ]+) (\d+) (\d+) (.+)", line):
                    role = fields[1]
                    if role == "back":
                        frame = {}
                    frame[role] = {"size": [int(fields[2]), int(fields[3])], "paint": fields[4]}
                    if role == "sort-chevron":
                        ink = frame.copy()
            labels = {"label", "sort-label", "breadcrumb-root", "breadcrumb-edit"}
            icons = {"back", "terminal", "grid-view", "search", "sort-chevron", "folder-actions"}
            if theme == "daylight":
                labels.add("new-folder-label")
                icons.add("new-folder-icon")
            if nested:
                labels.update({"breadcrumb-parent", "breadcrumb-leaf"})
                icons.add("chevron")
            assert set(ink) == labels | icons, ink
            font_material = "ceramic" if ceramic else "normal"
            assert all(re.fullmatch(rf"{font_material} [0-9a-f]{{64}}", ink[name]["paint"]) for name in labels), ink
            assert all(ink[name]["paint"] in {"exact", "vector"} for name in icons), ink
            assert ink["sort-chevron"]["paint"] == "vector", ink
            return ink

        def nested_sample():
            def open_item(name, path, ready, clicks=1):
                target = wait_for(lambda: item(name), f"{name} accessible bounds", files)
                click(target, window(RIGHT)["rect"], clicks)
                wait_for(lambda: folder(path) and item(ready), f"{path} loaded", files)
                return target

            open_item("Downloads", "~/Downloads", "By name")
            open_item("By name", "~/Downloads/By name", "Папка", clicks=2)
            open_item("Папка", "~/Downloads/By name/Папка", "Marker.txt", clicks=2)
            capture = artifacts / "200-nested.png"
            run("grim", "-l", "1", "-o", RIGHT, capture)
            stamp = toolbar_samples(nested=True)
            actual = window(RIGHT)["rect"]
            output = next(out["rect"] for out in state()["outputs"] if out["name"] == RIGHT)
            grid_sample(actual, output)
            if theme == "daylight":
                table = files_table_masks(capture, actual, output)
                (artifacts / "table-ink.json").write_text(json.dumps(table, indent=2) + "\n")
                result["table_ink"] = table
                if toolbar_ink:
                    actions = wait_for(lambda: item("Actions for Marker.txt"), "painted row actions bounds", files)
                    click(actions, actual)
                    copy_action = wait_for(lambda: item("Copy"), "row actions opened for Marker.txt", files)
                    click(copy_action, actual)
                    wait_for(lambda: item("Actions for Marker.txt") and not item("Copy"), "row actions closed", files)
                    before_scroll = item("Row 03.txt")
                    place_pointer(before_scroll, actual)
                    pointer.send("scroll 10")
                    wait_for(lambda: (row := item("Row 03.txt")) and row[1] < before_scroll[1],
                             "the visible table rows scroll", files)
                    scroll = artifacts / "200-table-scrolled.png"
                    run("grim", "-l", "1", "-o", RIGHT, scroll)
                    assert files_table_masks(scroll, actual, output, headings_only=True) == {
                        name: mask for name, mask in table.items() if name.startswith("header-")
                    }, "scrolled metadata changed the table headings"
            breadcrumb = open_item("By name", "~/Downloads/By name", "Папка")
            open_item("Home folder", "~", "Actions for Downloads")
            result["nested"] = {"parent_control": breadcrumb, "ink": stamp}

        def presented_count():
            return trace.read_text().count("shell-profile presented frame=")

        def grid_sample(actual, output):
            grid = wait_for(lambda: item("Grid"), "switch Files to grid", files)
            presented = presented_count()
            click(grid, actual)
            list_control = wait_for(lambda: item("List"), "grid layout control ready", files)
            cards = {name: wait_for(lambda: item(name), f"{name} grid card", files) for name in GRID_NAMES}
            assert cards[GRID_NAMES[0]][0] < cards[GRID_NAMES[1]][0], cards
            assert cards[GRID_NAMES[0]][1] == cards[GRID_NAMES[1]][1], cards
            regions = {name: (2*(x+8), 2*(y+(h+1)//2), 2*(x+w-8), 2*(y+h-5))
                       for name, (x, y, w, h) in cards.items()}
            actions = wait_for(lambda: item(f"Actions for {GRID_NAMES[0]}"), "grid actions bounds", files)
            x, y, w, h = actions
            regions["grid-actions"] = (2*(x+8), 2*(y+h//4), 2*(x+w-8), 2*(y+3*h//4))
            wait_for(lambda: presented_count() > presented, "grid frame presented", files)
            capture = artifacts / "200-grid.png"
            run("grim", "-l", "1", "-o", RIGHT, capture)
            # Compare the solid glyph strokes exactly. Thin antialias edges
            # composite over slightly different glass samples on the two canvases.
            result["grid"] = {"cards": cards, "actions": actions,
                              "ink": foreground_masks(capture, actual, output, regions,
                                                     light_ink=theme != "daylight", coverage=0.8)}
            (artifacts / "grid-ink.json").write_text(json.dumps(result["grid"], indent=2) + "\n")
            grid_search_sample(actual, output)
            click(list_control, actual)
            wait_for(lambda: item("Grid") and item(GRID_NAMES[0]), "Files returns to table view", files)

        def grid_search_sample(actual, output):
            search = wait_for(lambda: item("Search in folder"), "grid search control", files)
            x, y, w, h = search
            assert h == 40, search
            region = {"search": (2*(x+36), 2*(y+5), 2*(x+w-14), 2*(y+h-5))}

            def capture_ink(label):
                capture = artifacts / f"200-grid-search-{label}.png"
                run("grim", "-l", "1", "-o", RIGHT, capture)
                return foreground_masks(capture, actual, output, region,
                                       light_ink=theme != "daylight", coverage=0.8)["search"]

            placeholder = capture_ink("placeholder")
            dialog = "Search and filters"
            click(search, actual)
            entry, entry_box = wait_for(lambda: node("Search in folder", dialog), "search dialog field", files)
            click(entry_box, actual)
            query = GRID_NAMES[1].removesuffix(".txt")
            previous = presented_count()
            assert Atspi.EditableText.set_text_contents(entry, query)
            wait_for(lambda: Atspi.Text.get_text(entry, 0, -1) == query and presented_count() > previous,
                     "Unicode search text presented", files)
            assert Atspi.Text.get_caret_offset(entry) == len(query)
            end_frame = artifacts / "200-grid-search-dialog-end.png"
            run("grim", "-l", "1", "-o", RIGHT, end_frame)
            previous = presented_count()
            assert Atspi.Text.set_caret_offset(entry, len(query) - 1)
            wait_for(lambda: (Atspi.Text.get_caret_offset(entry) == len(query) - 1 and
                              presented_count() > previous), "moved search caret presented", files)
            moved_frame = artifacts / "200-grid-search-dialog.png"
            run("grim", "-l", "1", "-o", RIGHT, moved_frame)
            columns = dialog_caret_columns(end_frame, moved_frame, actual, output, entry_box)
            assert len(columns) == 4 and columns[1] == columns[0] + 1 and columns[3] == columns[2] + 1, columns
            assert columns[2] - columns[1] > 4, columns
            ex, ey, ew, eh = entry_box
            entry_ink = foreground_masks(moved_frame, actual, output, {
                "entry": (2*(ex+8), 2*(ey+5), 2*(ex+min(140,ew-8)), 2*(ey+eh-5))},
                light_ink=theme != "daylight", coverage=0.8)["entry"]
            assert Atspi.Text.set_caret_offset(entry, len(query))
            click([ex+columns[0]//2, ey, 1, eh], actual)
            wait_for(lambda: Atspi.Text.get_caret_offset(entry) == len(query) - 1,
                     "pointer places the caret on the painted character boundary", files)

            def apply():
                _, apply_box = wait_for(lambda: node("Apply", dialog), "Apply search filters", files)
                click(apply_box, actual)

            previous = presented_count()
            apply()
            wait_for(lambda: item("List") and item(GRID_NAMES[1]) and not item(GRID_NAMES[0]) and
                     presented_count() > previous, "grid filtered to the Unicode name", files)
            active = capture_ink("query")
            assert placeholder != active, (placeholder, active)
            assert item("Search in folder") == search
            result["grid_search"] = {"control": search, "entry": entry_box, "caret": len(query) - 1,
                                     "placeholder": placeholder, "query": active,
                                     "entry_ink": entry_ink, "caret_columns": columns}
            (artifacts / "grid-search-ink.json").write_text(json.dumps(result["grid_search"], indent=2) + "\n")
            click(search, actual)
            _, clear_box = wait_for(lambda: node("Clear filters", dialog), "Clear search filters", files)
            click(clear_box, actual)
            apply()
            wait_for(lambda: item("List") and item(GRID_NAMES[0]) and item(GRID_NAMES[1]),
                     "clearing search restores both grid cards", files)

        def move_sample(output, numerator, label, previous_frames=0):
            view = wait_for(lambda: window(output), f"native Files on {label}", files)
            desired = {"shm": tuple(size * 2 for size in SIZE) if fallback
                       else tuple((size * numerator + 60) // 120 for size in SIZE),
                       "buffer_scale": 2 if fallback else 1, "preferred_scale": None if fallback else numerator,
                       "destination": None if fallback else SIZE}
            def frame_sent():
                frames = committed_buffers(trace.read_text())
                return next((frame for frame in reversed(frames[0 if fallback else previous_frames:])
                             if frame == desired), None)
            frame = wait_for(frame_sent, f"{label} committed exact SHM, scale and viewport", files)
            back = wait_for(lambda: item("Back"), f"{label} Back accessible bounds", files)
            control_box = wait_for(lambda: item("New folder"), f"{label} New folder accessible bounds", files)
            assert back[3] == control_box[3] == 40, (back, control_box)
            wait_for(lambda: folder("~") and item("Actions for Downloads"), f"{label} root content ready", files)
            download = wait_for(lambda: item("Downloads"), f"{label} Downloads accessible bounds", files)
            click(download, view["rect"])
            wait_for(lambda: folder("~/Downloads") and item("Scale check.txt"), f"{label} pointer hits Downloads", files)
            click(back, view["rect"])
            wait_for(lambda: folder("~") and item("Actions for Downloads"), f"{label} pointer hits Back", files)
            capture = artifacts / f"{label}.png"
            run("grim", "-l", "1", "-o", output, capture)
            result["phases"][label] = {"geometry": view["rect"], "frame": frame, "controls": {
                "Back": back, "New folder": control_box}}
            if toolbar_ink or toolbar_reference:
                result["phases"][label]["ink"] = toolbar_samples()
                if label == "200":
                    caption = {name: wait_for(lambda: item(name), f"{name} caption control", files)
                               for name in ("Minimize", "Maximize", "Close window")}
                    assert all(bounds[3] == 40 for bounds in caption.values()), caption
                    regions = {"caption-icon": (65, 40, 118, 91), "caption-title": (122, 34, 239, 91)}
                    for name, (x, y, w, h) in caption.items():
                        cx, cy = 2*x+w, 2*y+h
                        regions[name] = (cx-24, cy-24, cx+24, cy+24)
                    output_rect = next(out["rect"] for out in state()["outputs"] if out["name"] == output)
                    result["caption"] = {"controls": caption, "ink": foreground_masks(
                        capture, view["rect"], output_rect, regions, light_ink=theme != "daylight", coverage=0.8)}
                    (artifacts / "caption-ink.json").write_text(json.dumps(result["caption"], indent=2) + "\n")
            return view

        if toolbar_reference:
            move_sample(RIGHT, 240, "200")
            result["outputs"] = state()["outputs"]
            nested_sample()
            reference = json.loads(toolbar_reference.read_text())
            baseline = reference["phases"]["200"]
            actual = result["phases"]["200"]
            assert actual["ink"] == baseline["ink"] and actual["controls"] == baseline["controls"], (actual, baseline)
            assert result["nested"] == reference["nested"], (result["nested"], reference["nested"])
            if theme == "daylight":
                assert result["table_ink"] == reference["table_ink"], (result["table_ink"], reference["table_ink"])
            assert result["grid"] == reference["grid"], (result["grid"], reference["grid"])
            assert result["grid_search"] == reference["grid_search"], (result["grid_search"], reference["grid_search"])
            assert result["caption"] == reference["caption"], (result["caption"], reference["caption"])
        elif toolbar_ink:
            low = move_sample(LEFT, 120, "100")
            window_id = str(low["id"])
            result["outputs"] = state()["outputs"]

            def sample_after(output, numerator, label, *command):
                recorded = len(committed_buffers(trace.read_text()))
                run(*command)
                assert str(move_sample(output, numerator, label, recorded)["id"]) == window_id

            sample_after(RIGHT, 150, "125", control, "window", window_id, "move", RIGHT)
            sample_after(RIGHT, 180, "150", "wlr-randr", "--output", RIGHT, "--scale", "1.5")
            sample_after(RIGHT, 240, "200", "wlr-randr", "--output", RIGHT, "--scale", "2")
            original_sort = result["phases"]["200"]["ink"]["sort-label"]

            def choose_sort(name):
                sort = wait_for(lambda: item("Sort by"), "Sort by accessible bounds", files)
                click(sort, window(RIGHT)["rect"])
                option = wait_for(lambda: item(name), f"{name} in the sort menu", files)
                click(option, window(RIGHT)["rect"])
                wait_for(lambda: not item(name) and item("Actions for Downloads"), f"{name} applied", files)

            def changed_sort():
                stamp = toolbar_samples()["sort-label"]
                return stamp if stamp != original_sort else None

            choose_sort("Newest first")
            newest_sort = wait_for(changed_sort, "Newest first rendered at 200%", files)
            assert newest_sort["size"] == original_sort["size"], (newest_sort, original_sort)
            run("grim", "-l", "1", "-o", RIGHT, artifacts / "200-newest.png")
            choose_sort("By name")
            wait_for(lambda: toolbar_samples()["sort-label"] == original_sort, "By name ink restored", files)
            result["sort_change"] = {"By name": original_sort, "Newest first": newest_sort}
            nested_sample()
            sample_after(LEFT, 120, "100-after-unplug", "wlr-randr", "--output", RIGHT, "--off")
            run("wlr-randr", "--output", RIGHT, "--on", "--custom-mode", right_mode + "@60Hz",
                "--scale", "2", "--transform", "90", "--pos", f"{right_x},0")
            if not window(RIGHT):
                run(control, "window", window_id, "move", RIGHT)
            assert str(move_sample(RIGHT, 240, "200-after-replug")["id"]) == window_id
            phases = result["phases"]
            for role in phases["100"]["ink"]:
                initial = phases["100"]["ink"][role]
                assert initial == phases["100-after-unplug"]["ink"][role], (role, phases)
                final = phases["200"]["ink"][role]
                assert final == phases["200-after-replug"]["ink"][role], (role, phases)
                assert all(abs(high - 2*low) <= 1 for low, high in zip(initial["size"], final["size"])), (role, phases)
        else:
            move_sample(LEFT, 180, "qhd-150")
            result["outputs"] = state()["outputs"]
            recorded = len(committed_buffers(trace.read_text()))
            run(control, "window", str(window(LEFT)["id"]), "move", RIGHT)
            move_sample(RIGHT, 150, "portrait-125", recorded)
            recorded = len(committed_buffers(trace.read_text()))
            run(control, "window", str(window(RIGHT)["id"]), "move", LEFT)
            move_sample(LEFT, 180, "qhd-150-return", recorded)
        traffic = trace.read_text()
        if toolbar_reference:
            assert "canvas density 2.0x (outputs)" in traffic, "uniform 200% must use the 2x material canvas"
        elif toolbar_ink:
            assert "canvas density 2.0x" not in traffic, "mixed scale must keep the original material canvas"
        if fallback:
            assert not re.search(r'\.bind\([0-9]+, "wp_fractional_scale_manager_v1"', traffic)
            assert ".get_viewport(" not in traffic
        else:
            assert re.search(r'\.bind\([0-9]+, "wp_fractional_scale_manager_v1"', traffic)
            assert re.search(r'\.bind\([0-9]+, "wp_viewporter"', traffic)
            assert ".get_fractional_scale(" in traffic and ".get_viewport(" in traffic
        cursor = re.findall(r"wl_pointer" + ID + r"\.set_cursor\([0-9]+, (wl_surface" + ID + r"),", traffic)
        assert cursor and re.search(re.escape(cursor[-1]) + r"\.set_buffer_scale\(2\)", traffic)
        result["independent_cursor_buffer_scale"] = 2
        if helper:
            assert "shell-profile glass frame=" in traffic and "CPU material fallback" not in traffic
        (artifacts / "results.json").write_text(json.dumps(result, indent=2) + "\n")

    mode = "uniform 200% and matching mixed-output toolbar ink" if toolbar_reference else (
        "100%/125%/150%/200% toolbar ink and hotplug" if toolbar_ink else (
            "integer fallback without fractional-scale" if fallback else "125%/150% SHM and viewport"))
    print(f"PASS {mode}, mixed-output transfer, two 40 lp controls and pointer hitboxes")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--helper", action="store_true", help="use the packaged GPU glass helper")
    parser.add_argument("--ceramic", action="store_true", help="require Ceramic ink in the Files toolbar check")
    parser.add_argument("--theme", default="daylight", choices=("daylight", "graphite", "aurora", "amoled"))
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--fallback", action="store_true", help="expect a compositor without fractional-scale")
    mode.add_argument("--toolbar-ink", action="store_true", help="check the final Files toolbar raster across a DPI change and hotplug")
    mode.add_argument("--toolbar-ink-reference", type=Path, help="compare a fresh uniform 200%% run with the mixed-DPI results.json")
    args = parser.parse_args()
    if args.ceramic and not (args.toolbar_ink or args.toolbar_ink_reference):
        parser.error("--ceramic needs a toolbar ink check")
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.helper, args.fallback, args.toolbar_ink,
             args.toolbar_ink_reference, args.ceramic, args.theme)
