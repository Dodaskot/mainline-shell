#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check localized German Files controls and literal filenames in a Wayland session."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import subprocess

from PIL import Image

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


NAMES = ("Home folder", "Search in folder", "By name")
GERMAN_SORT_TITLE = "Sortieren nach"
GERMAN_SORT = ("Nach Name", "Neueste zuerst", "Älteste zuerst", "Größte zuerst")
GERMAN_CAPTION = ("Fenster schließen", "Maximieren", "Minimieren")


def exercise(stage, output, profile, gpu=False):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    home.mkdir()
    for name, age in zip(NAMES, (3, 1, 2)):
        path = home / name
        path.write_text(f"Literal filename fixture: {name}\n")
        timestamp = 1700000000 - age * 3600
        os.utime(path, (timestamp, timestamp))
    config = runtime / "config/mainline-shell"
    config.mkdir(parents=True)
    (config / "settings.json").write_text(json.dumps({"theme": "daylight", "language": 2, "animation": 5}))
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib),
               MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if gpu else "0",
               MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_HELPER=str(lib / "desktop.py"),
               MAINLINE_SHELL_SIZE="1120x690", WLR_HEADLESS_OUTPUTS="1", LC_ALL="C.UTF-8", LANGUAGE="en",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", GTK_USE_PORTAL="0")

    mobile = profile == "mobile"
    env["MAINLINE_SHELL_SESSION_PROFILE"] = profile
    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, output / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                                          "native Files output", compositor)
        if mobile:
            subprocess.run(["wlr-randr", "--output", "HEADLESS-1", "--custom-mode", "1080x2408@60Hz",
                            "--scale", "2"], env=env, check=True, timeout=5)
        arguments = ["--shell"] if mobile else ["--desktop-page", "files"]
        client = stack.enter_context(process([stage / "bin/mainline-shell", *arguments],
                                             env, output / "files.log"))
        Atspi.init()
        registry = Atspi.get_desktop(0)

        def children(node):
            try:
                node.clear_cache()
                return [child for index in range(node.get_child_count()) if (child := node.get_child_at_index(index))]
            except GLib.Error:
                return []

        def nodes(page="Dateien"):
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                for app in children(registry):
                    if app.get_process_id() != client.pid:
                        continue
                    for frame in children(app):
                        if frame.get_name() == page:
                            return {node.get_name(): node for node in children(frame)
                                    if node.get_state_set().contains(Atspi.StateType.SHOWING)}
            except GLib.Error:
                # The renderer may replace the sheet between enumerating nodes and querying a child.
                return {}
            return {}

        def matching(*names):
            found = nodes()
            return found if all(name in found for name in names) else None

        def capture(filename):
            subprocess.run(["grim", "-l", "1", output / filename], env=env, check=True, timeout=5)

        def sort_menu():
            found = matching(*GERMAN_SORT)
            if found and found[GERMAN_SORT[0]].get_parent().get_description() == GERMAN_SORT_TITLE:
                return found
            return None

        def capture_sort(filename):
            def heading_visible():
                capture(filename)
                words = subprocess.check_output(
                    ["tesseract", output / filename, "stdout", "-l", "eng", "--psm", "11"],
                    stderr=subprocess.DEVNULL, text=True, timeout=8)
                (output / (Path(filename).stem + ".ocr.txt")).write_text(words)
                return GERMAN_SORT_TITLE in " ".join(words.split())

            wait_for(heading_visible, "visible German sort menu title", client)

        def box(node):
            rect = node.get_extents(Atspi.CoordType.WINDOW)
            return rect.x, rect.y, rect.width, rect.height

        def tap(pointer, node, width, height):
            x, y, w, h = box(node)
            assert 0 < w <= width and 0 < h <= height and 0 <= x < x + w <= width and 0 <= y < y + h <= height
            pointer.send(f"move {x + w // 2} {y + h // 2} {width} {height}")
            pointer.send("press")
            pointer.send("release")

        def menu_boxes(names, columns):
            found = matching(*names)
            if not found:
                return None
            bounds = [box(found[name]) for name in names]
            return bounds if {item[3] for item in bounds} == {48} and len({item[0] for item in bounds}) == columns else None

        if mobile:
            files = wait_for(lambda: nodes("Startseite").get("Dateien") or nodes("Home").get("Dateien"),
                             "mobile Files launcher", client)
            assert files.do_action(0)
        rows = wait_for(lambda: matching(*NAMES), "literal English filenames", client)
        assert all(rows[name].get_extents(Atspi.CoordType.WINDOW).width > 0 for name in NAMES)
        if gpu:
            wait_for(lambda: "glass on the GPU:" in (output / "files.log").read_text(), "GPU material", client)
        capture("files.png")
        toolbar = ("Im Ordner suchen", GERMAN_SORT_TITLE)
        if not mobile:
            toolbar = ("Persönlicher Ordner", *toolbar)
        initial = wait_for(lambda: matching(*NAMES, *toolbar), "German Files controls alongside literal filenames", client)
        if not mobile:
            wait_for(lambda: matching(*GERMAN_CAPTION), "German caption buttons", client)
        sort = initial.get(GERMAN_SORT_TITLE)
        assert sort and sort.do_action(0), "Open the Files sort menu"
        menu = wait_for(sort_menu, "German sort menu title and all four options", client)
        assert not {"By name", "Newest first", "Oldest first", "Largest first"}.intersection(menu)
        capture_sort("sort.png")
        responsive = None
        if mobile:
            pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
            portrait = wait_for(lambda: menu_boxes(GERMAN_SORT, 1), "48 lp portrait sort options", client)
            assert portrait[0][2] >= 480, portrait
            subprocess.run(["wlr-randr", "--output", "HEADLESS-1", "--transform", "90"],
                           env=env, check=True, timeout=5)
            landscape = wait_for(lambda: menu_boxes(GERMAN_SORT, 2), "48 lp landscape sort options in two columns", client)
            span = max(x + w for x, y, w, h in landscape) - min(item[0] for item in landscape)
            assert span >= 640, landscape
            capture_sort("sort-rotated.png")
            tap(pointer, nodes()["Größte zuerst"], 1204, 540)
            expected_order = sorted(NAMES, key=lambda name: (home / name).stat().st_size, reverse=True)

            def largest_files():
                found = matching(*NAMES)
                return found if found and sorted(NAMES, key=lambda name: box(found[name])[1]) == expected_order else None

            ordered = wait_for(largest_files, "largest-first file list", client)
            list_width = box(ordered["Search in folder"])[2]
            assert list_width >= 630, list_width
            capture("files-rotated.png")
            with Image.open(output / "sort-rotated.png") as scrim, Image.open(output / "files-rotated.png") as base:
                # The modal dim covers the output to the left of the centered Files column too.
                x, y = 40, 60
                assert sum(scrim.getpixel((x, y))[:3]) < sum(base.getpixel((x, y))[:3]) - 70
            tap(pointer, ordered["Sortieren nach"], 1204, 540)
            wait_for(lambda: menu_boxes(GERMAN_SORT, 2), "reopened landscape sort", client)
            subprocess.run(["wlr-randr", "--output", "HEADLESS-1", "--transform", "normal"],
                           env=env, check=True, timeout=5)
            wait_for(lambda: menu_boxes(GERMAN_SORT, 1), "sort after returning to portrait", client)
            menu = wait_for(sort_menu, "German sort menu after returning to portrait", client)
            capture_sort("sort-portrait-return.png")
            responsive = {"sort_portrait": portrait, "sort_landscape": landscape, "landscape_list_width": list_width}
        expected_orders = {
            "Neueste zuerst": sorted(NAMES, key=lambda name: (home / name).stat().st_mtime_ns, reverse=True),
            "Älteste zuerst": sorted(NAMES, key=lambda name: (home / name).stat().st_mtime_ns),
            "Größte zuerst": sorted(NAMES, key=lambda name: (home / name).stat().st_size, reverse=True),
            "Nach Name": sorted(NAMES),
        }

        def ordered_rows(expected):
            rows = matching(*NAMES, *toolbar)
            if rows and sorted(NAMES, key=lambda name: box(rows[name])[1]) == expected:
                return rows
            return None

        for choice, expected in expected_orders.items():
            assert menu[choice].do_action(0), choice
            rows = wait_for(lambda: ordered_rows(expected), f"literal filenames ordered by {choice}", client)
            if choice != GERMAN_SORT[0]:
                assert rows[GERMAN_SORT_TITLE].do_action(0)
                menu = wait_for(sort_menu, "reopened German sort menu", client)
        if mobile:
            folder_label = next(name for name in nodes() if name in ("Folder actions", "Ordneraktionen"))
            tap(pointer, nodes()[folder_label], 540, 1204)
            folder = wait_for(lambda: matching("Neue Textdatei", "Alle auswählen", "Aktualisieren", "Schließen"),
                              "folder actions", client)
            assert {box(folder[name])[3] for name in ("Neue Textdatei", "Alle auswählen", "Aktualisieren")} == {48}
            capture("folder-actions.png")
            tap(pointer, folder["Schließen"], 540, 1204)
            context_name = next(name for name in nodes() if name.endswith(NAMES[0]) and name != NAMES[0])
            assert box(nodes()[context_name])[2:] == (48, 48)
            tap(pointer, nodes()[context_name], 540, 1204)
            context = wait_for(lambda: matching("Auswählen", "Schließen"), "file context actions", client)
            copy_name = next(name for name in context if name in ("Copy", "Kopieren"))
            assert {box(context[name])[3] for name in ("Auswählen", copy_name)} == {48}
            capture("file-context.png")
            tap(pointer, context["Auswählen"], 540, 1204)
            selected = wait_for(lambda: matching("Abbrechen", copy_name, folder_label), "file selection controls", client)
            capture("selection.png")
            tap(pointer, selected[folder_label], 540, 1204)
            selection_actions = wait_for(lambda: matching("Archivieren", "Abbrechen", "Schließen"), "selection actions", client)
            assert box(selection_actions["Archivieren"])[3] == 48
            capture("selection-actions.png")
            tap(pointer, selection_actions["Abbrechen"], 540, 1204)
            normal = wait_for(lambda: matching(*NAMES, "Sortieren nach", context_name), "cleared file selection", client)
            capture("files-before-copy.png")
            tap(pointer, normal[context_name], 540, 1204)
            to_copy = wait_for(lambda: matching(copy_name), "copy action", client)
            tap(pointer, to_copy[copy_name], 540, 1204)
            wait_for(lambda: matching(*NAMES, "Sortieren nach"), "returned to file list after Copy", client)
            with Image.open(output / "files-before-copy.png") as base:
                before = base.getpixel((310, 2050))

            def toast_visible():
                capture("copy-toast.png")
                with Image.open(output / "copy-toast.png") as image:
                    pixel = image.getpixel((310, 2050))
                return sum(abs(a - b) for a, b in zip(pixel[:3], before[:3])) > 55

            wait_for(toast_visible, "a visible file copy toast in the reflowed list", client)
        for name in NAMES:
            assert (home / name).read_text() == f"Literal filename fixture: {name}\n"
        result = {"profile": profile, "gpu": gpu, "toolbar": toolbar, "sort_title": GERMAN_SORT_TITLE,
                  "sort_options": GERMAN_SORT, "applied_orders": expected_orders,
                  "literal_filenames": list(NAMES), "responsive": responsive}
        (output / "result.json").write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n")
        print(json.dumps(result, ensure_ascii=False), flush=True)


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--profile", choices=("desktop", "mobile"), default="desktop")
    parser.add_argument("--gpu", action="store_true", help="run the same GUI assertions with the GPU helper")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.profile, args.gpu)
