#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check the Files window's painted work area and input after native maximize."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import select
from statistics import median
import subprocess

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


OUTPUT = "HEADLESS-1"
CASE_MODES = (
    ("portrait-90", "1920x1080", "90", "1", (1080, 1920)),
    ("portrait-270", "1920x1080", "270", "1", (1080, 1920)),
    ("qhd", "2560x1440", "normal", "1", (2560, 1440)),
    ("portrait-scaled", "1920x1080", "270", "1.25", (864, 1536)),
)
TOP_GAP = 4  # the top panel floats this far below the output edge and counts it in its reserve (CHROME_TOP_GAP in ui/chrome.h)
PANEL = 38
TOP = PANEL + TOP_GAP
DOCK_EXTENT = 84 + 10  # height and bottom gap, for pointer samples above the floating dock
WALLPAPER = (14, 16, 19)
ROW = re.compile(r"file-(\d{2})\.txt")
LONG_NAME = "00-Recording notes and measurements for the annual desktop projection and archive review.txt"


def painted_rows(reference, frame):
    """Find the bounds of lines with a visible change across the work area."""
    difference = ImageChops.difference(reference, frame)
    red, green, blue = difference.split()
    mask = ImageChops.lighter(ImageChops.lighter(red, green), blue)
    width, height = mask.size
    ys = [y for y in range(TOP, height)
          if sum(mask.crop((0, y, width, y + 1)).histogram()[13:]) > width * .05]
    return (ys[0], ys[-1] + 1) if ys else (0, 0)


def exercise(stage, artifacts, selected, gpu=False):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    documents = home / "Documents"
    documents.mkdir(parents=True)
    for index in range(64):
        (documents / f"file-{index:02}.txt").write_text(f"Independent Files fixture {index}\n")
    config = runtime / "config/mainline-shell"
    config.mkdir(parents=True)
    (config / "settings.json").write_text(json.dumps(
        {"theme": "graphite", "language": 0, "animation": 5, "effects": 2 if gpu else 1}))
    (config / "desktop.json").write_text(json.dumps({"panel_defaults":{"height":PANEL, "dock_mode":"always"}}))
    (config.parent / "user-dirs.dirs").write_text('XDG_DOCUMENTS_DIR="$HOME/Documents"\n')
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib),
               MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if gpu else "0", MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_SESSION="1", GDK_BACKEND="wayland", WLR_HEADLESS_OUTPUTS="1",
               LC_ALL="C.UTF-8", LANGUAGE="en", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system",
               PIPEWIRE_RUNTIME_DIR=str(runtime), MAINLINE_SHELL_IIO_ROOT=str(runtime / "absent-iio"))
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    registry = Atspi.get_desktop(0)
    observations = {}
    failures = []

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "native Wayland socket", compositor)
        desktop = stack.enter_context(process([lib / "native-session-start"], env, artifacts / "chrome.log"))
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ready"

        def run(*args):
            return subprocess.check_output(args, env=env, timeout=5)

        def state():
            return json.loads(run(lib / "mainline-desktop-control", "state"))

        def window():
            return next((entry for entry in state()["windows"]
                         if entry["app"] == "org.dodaskot.MainlineShell.Files" and entry["rect"]["width"]), None)

        def children(node):
            node.clear_cache()
            return (node.get_child_at_index(i) for i in range(node.get_child_count()))

        def page():
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                return next((frame for app in children(registry) if app for frame in children(app)
                             if frame and frame.get_name() == "Files"), None)
            except GLib.Error:
                return None

        def boxes():
            frame = page()
            return [(item.get_name(), item.get_extents(Atspi.CoordType.WINDOW)) for
                    item in children(frame) if item] if frame else []

        def box(name):
            try:
                return min((rect for label, rect in boxes() if label == name and rect.width > 0),
                           key=lambda rect: rect.x, default=None)
            except GLib.Error:
                return None

        def rows():
            try:
                visible = []
                for name, rect in boxes():
                    match = ROW.fullmatch(name)
                    if rect.width > 0 and (match or name == LONG_NAME):
                        visible.append((int(match[1]) if match else -1, rect.y, rect.height, rect.width))
                return sorted(visible)
            except GLib.Error:
                return []

        def focused_row():
            try:
                frame = page()
                if frame:
                    for item in children(frame):
                        if item and (match := ROW.fullmatch(item.get_name())):
                            if item.get_state_set().contains(Atspi.StateType.FOCUSED):
                                return int(match[1])
            except GLib.Error:
                pass

        def key(code):
            for value in (1, 0):
                keyboard.stdin.write(f"k {code} {value}\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ok"

        def grab(name, size):
            path = artifacts / (name + ".png")
            run("grim", "-s", "1", "-l", "1", "-o", OUTPUT, path)
            with Image.open(path) as image:
                assert image.size == size, (name, image.size, size)
                return image.convert("RGB")

        for label, mode, transform, scale, size in CASE_MODES:
            if selected and label != selected:
                continue
            long_file = documents / LONG_NAME
            if label == "qhd":
                long_file.write_text("Long filename fixture.\n")
            width, height = size
            run("wlr-randr", "--output", OUTPUT, "--custom-mode", mode + "@60Hz", "--transform", transform,
                "--scale", scale, "--pos", "0,0")
            wait_for(lambda: any(item["name"] == OUTPUT and item["transform"] == transform and
                                 item["scale"] == float(scale) and
                                 (item["rect"]["width"], item["rect"]["height"]) == size
                                 for item in state()["outputs"]), f"{label} logical output", compositor)
            def background():
                frame = grab(label + "-background", size)
                # Wait until the isolated shell wallpaper and top panel have both painted.
                if (all(frame.getpixel((x, y)) == WALLPAPER
                        for x in (width // 8, width // 2, width * 7 // 8)
                        for y in (TOP + 6, height // 2, height - DOCK_EXTENT - 28)) and
                        frame.crop((4, TOP_GAP, width-4, TOP)).convert("L").getextrema()[1] > 90):
                    return frame

            reference = wait_for(background, f"{label} painted shell background", desktop)
            args = [stage / "bin/mainline-shell", "--desktop-page", "files"]
            with process(args, dict(env, MAINLINE_SHELL_SIZE="832x700", WAYLAND_DEBUG="client"),
                         artifacts / (label + "-files.log")) as files:
                def click(name):
                    target = wait_for(lambda: box(name), f"{label} {name} visible bounds", files)
                    rect = window()["rect"]
                    x, y = rect["x"] + target.x + target.width // 2, rect["y"] + target.y + target.height // 2
                    assert 0 < x < width and 0 < y < height, (label, name, x, y)
                    pointer.send(f"move {x} {y} {width} {height}")
                    pointer.send("press")
                    pointer.send("release")

                def path_is(path):
                    frame = page()
                    return frame and frame.get_description() == path

                def painted_file_rows(frame, window_rect):
                    # The matte Graphite pane can be close to the test wallpaper. Check bright
                    # filename pixels in each accessibility rectangle, even on a wide output.
                    painted = []
                    for name, row in boxes():
                        if (not ROW.fullmatch(name) and name != LONG_NAME) or row.height < 24:
                            continue
                        x, y = window_rect["x"] + row.x, window_rect["y"] + row.y
                        probe = (x, y, x + min(row.width, 120), y + row.height)
                        difference = ImageChops.difference(frame.crop(probe), reference.crop(probe)).convert("L")
                        if sum(difference.histogram()[88:]) >= 36:
                            painted.append(row.y + row.height)
                    return painted

                def name_ink_width(frame, rect):
                    row = box(LONG_NAME)
                    assert row and row.height == 40
                    # Measure the filename's visible glyphs between its fixed
                    # icon and metadata columns. The theme's canvas is dark.
                    start = rect["x"] + row.x + 30
                    end = rect["x"] + row.x + row.width - 156
                    y = rect["y"] + row.y
                    mask = frame.crop((start, y + 6, end, y + row.height - 6)).convert("L")
                    return max((i % mask.width for i, pixel in enumerate(mask.tobytes())
                                if pixel >= 160), default=0) + 1

                original = wait_for(window, f"{label} Files toplevel", files)["rect"]
                wait_for(lambda: path_is("~") and box("Actions for Documents"), f"{label} Home folder", files)
                click("Documents")
                try:
                    wait_for(lambda: path_is("~/Documents") and box("file-00.txt"), f"{label} directory", files)
                except RuntimeError:
                    grab(label + "-directory-failed", size)
                    frame = page()
                    print(label, frame.get_description() if frame else None,
                          [name for name, _ in boxes()][:18], flush=True)
                    raise
                original_rows = rows()
                original_caption = box("Maximize").y
                control_labels = ("Back", "New folder", "Search in folder")

                def control_sizes(caption):
                    return {name: [box(name).width, box(name).height] for name in (*control_labels, caption)}

                floating_controls = control_sizes("Maximize")
                original_frame = grab(label + "-windowed", size)
                original_bounds = painted_rows(reference, original_frame)
                normal_ink = name_ink_width(original_frame, original) if label == "qhd" else 0
                assert len(painted_file_rows(original_frame, original)) >= len(original_rows) - 2
                click("Maximize")

                def committed_work_area():
                    entry = window()
                    if entry and entry["maximized"]:
                        rect = entry["rect"]
                        if rect["width"] == width and abs(rect["height"] - (height - TOP)) <= 4:
                            return rect

                maximized = wait_for(committed_work_area, f"{label} committed maximized geometry", files)
                wait_for(lambda: box("Restore size") and len(rows()) >= len(original_rows),
                         f"{label} maximized content", files)
                frame = grab(label + "-maximized", size)
                bounds = painted_rows(reference, frame)
                max_rows = rows()
                painted_list = painted_file_rows(frame, maximized)
                caption_y = box("Restore size").y
                row_height = median(item[2] for item in max_rows)
                maximized_controls = control_sizes("Restore size")
                observations[label] = {"mode":mode, "transform":transform, "scale":float(scale), "output":size,
                                       "windowed_rect":original, "maximized_rect":maximized,
                                       "windowed_painted_y":original_bounds, "painted_y":bounds,
                                       "caption_surface_y":caption_y,
                                       "windowed_rows":len(original_rows), "maximized_rows":len(max_rows),
                                       "list_bottom_surface_y":max(point + h for _, point, h, _ in max_rows),
                                       "row_height":row_height, "floating_controls":floating_controls,
                                       "maximized_controls":maximized_controls,
                                       "painted_filename_rows":len(painted_list),
                                       "last_painted_filename_surface_y":max(painted_list, default=0)}
                record = observations[label]
                if label == "qhd":
                    wide_ink = name_ink_width(frame, maximized)
                    record["filename_ink_width"] = [normal_ink, wide_ink]
                    assert wide_ink >= normal_ink + 320, record
                    assert maximized_controls["Search in folder"][0] >= floating_controls["Search in folder"][0] + 1200, record
                (artifacts / "observations.json").write_text(json.dumps(observations, indent=2))
                print(label, json.dumps(record), flush=True)

                assert maximized["y"] == TOP and maximized["height"] >= height - TOP - 4, maximized
                for floating, expanded in zip(floating_controls.values(), maximized_controls.values()):
                    assert abs(floating[1]-expanded[1]) <= 1, record
                assert abs(median(item[2] for item in original_rows) - row_height) <= 1, record
                content_bottom = record["list_bottom_surface_y"]
                dock_top = height - DOCK_EXTENT - maximized["y"]
                exposed_rows = [y + h for _, y, h, _ in max_rows if y + h <= dock_top]
                exposed_paint = [end for end in painted_list if end <= dock_top]
                record["exposed_filename_rows"] = len(exposed_paint)
                if not (TOP <= bounds[0] <= TOP + 44 and len(exposed_paint) >= len(exposed_rows) - 2 and
                        max(exposed_paint, default=0) >= dock_top - row_height - 4 and
                        0 <= caption_y < 60 and content_bottom >= maximized["height"] - 128 and
                        len(max_rows) >= len(original_rows) + 5 and 20 <= row_height <= 72 and
                        box("Home folder")):
                    failures.append(f"{label}: Files does not fill the work area")
                    continue
                if gpu:
                    storage = box("Storage")
                    x = maximized["x"] + storage.x + storage.width - 16
                    y = maximized["y"] + storage.y + storage.height // 2
                    # Check the panel behind the last shortcut, below the old atlas boundary.
                    assert frame.getpixel((x, y)) != reference.getpixel((x, y)), (label, x, y)
                    log = (artifacts / (label + "-files.log")).read_text()
                    assert "glass on the GPU:" in log and "CPU material fallback" not in log

                # Pick a row just above the dock, then use the real keyboard
                # to pass the end of the viewport.
                exposed = max(idx for idx, y, h, _ in max_rows if y + h <= maximized["height"] - DOCK_EXTENT - 15)
                last = max(idx for idx, y, h, _ in max_rows if y + h <= maximized["height"] - 15)
                click(f"file-{exposed:02}.txt")
                wait_for(lambda: focused_row() == exposed, f"{label} lower row takes pointer focus", files)
                point = box(f"file-{last:02}.txt").y
                for index in range(exposed + 1, last + 4):
                    key(108)  # Down
                    wait_for(lambda: focused_row() == index, f"{label} keyboard focuses file {index}", files)
                assert rows()[0][0] > max_rows[0][0] and box(f"file-{last:02}.txt").y < point
                grab(label + "-scrolled", size)
                first = rows()[0][0]
                x = maximized["x"] + maximized["width"] // 2
                y = maximized["y"] + maximized["height"] - DOCK_EXTENT - 24
                pointer.send(f"move {x} {y} {width} {height}")
                pointer.send("scroll 50")
                wait_for(lambda: (visible := rows()) and visible[0][0] > first,
                         f"{label} wheel over lower list", files)
                record["first_row_after_wheel"] = rows()[0][0]
                click("Restore size")
                restored = wait_for(lambda: (entry := window()) and not entry["maximized"] and
                                    entry["rect"]["width"] == original["width"] and entry["rect"],
                                    f"{label} restored Files geometry", files)
                wait_for(lambda: box("Maximize") and path_is("~/Documents"), f"{label} restored Files content", files)
                assert (restored["width"], restored["height"]) == (original["width"], original["height"]), restored
                record["restored_rect"] = restored
                record["last_focus_after_scrolling"] = last + 3
                restored_frame = grab(label + "-restored", size)
                restored_bounds = painted_rows(reference, restored_frame)
                assert abs(box("Maximize").y - original_caption) <= 3
                restored_controls = control_sizes("Maximize")
                assert all(abs(restored_size[1]-floating[1]) <= 1
                           for restored_size, floating in zip(restored_controls.values(), floating_controls.values())), record
                assert restored["y"] <= restored_bounds[0] <= restored["y"] + 44, restored_bounds
                # The scrolled list can show a different partial row at the bottom.
                painted_restored = painted_file_rows(restored_frame, restored)
                assert len(painted_restored) >= len(rows()) - 2 and max(painted_restored, default=0) >= restored["height"]-100
                record["restored_painted_y"] = restored_bounds
            long_file.unlink(missing_ok=True)
            (artifacts / "observations.json").write_text(json.dumps(observations, indent=2))

    assert not failures, "; ".join(failures)


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--case", choices=[mode[0] for mode in CASE_MODES])
    parser.add_argument("--gpu", action="store_true", help="use the packaged GPU helper and check sidebar glass")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.case, args.gpu)
