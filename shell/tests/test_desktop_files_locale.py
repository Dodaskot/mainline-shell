#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check German and Ukrainian Files controls and literal filenames in a Wayland session."""
import argparse
import csv
from contextlib import ExitStack, closing
from dataclasses import dataclass
import json
import os
from pathlib import Path
import re
import subprocess
import time
import unicodedata

from PIL import Image, ImageOps

import ocr_text
from private_bus import start_private_test
from test_desktop_fractional_scale import foreground_samples
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


NAMES = ("Home folder", "Search in folder", "By name")
GERMAN_CAPTION = ("Fenster schließen", "Maximieren", "Minimieren")


@dataclass(frozen=True)
class FilesLocale:
    setting: int
    ocr: str
    home: str
    files: str
    home_folder: str
    search: str
    sort_title: str
    sort_options: tuple[str, str, str, str]
    filters: str
    modified: str
    dates: tuple[str, str, str]
    clear: str
    apply: str
    edit_path: str
    edit_short: str
    folder_path: str
    open_folder: str
    cancel: str
    space: str
    folder_actions: str
    volumes: str
    copy: str
    move: str
    close: str


LOCALES = {
    "de": FilesLocale(2, "deu", "Startseite", "Dateien", "Persönlicher Ordner", "Im Ordner suchen",
                      "Sortieren nach", ("Nach Name", "Neueste zuerst", "Älteste zuerst", "Größte zuerst"),
                      "Suche und Filter", "Geändert", ("Beliebiges Datum", "Letzte 7 Tage", "Letzte 30 Tage"),
                      "Filter leeren", "Anwenden", "Ordnerpfad bearbeiten", "Ändern", "Ordnerpfad", "Ordner öffnen",
                      "Abbrechen", "Leertaste", "Ordneraktionen", "Datenträger", "Kopieren", "Verschieben", "Schließen"),
    "uk": FilesLocale(1, "ukr", "Домівка", "Файли", "Домівка", "Пошук у папці",
                      "Сортувати за", ("За назвою", "Спочатку новіші", "Спочатку старіші", "Спочатку більші"),
                      "Пошук і фільтри", "Дата зміни", ("Будь-яка дата", "За 7 днів", "За 30 днів"),
                      "Очистити фільтри", "Застосувати", "Змінити шлях до папки", "Змінити", "Шлях до папки", "Відкрити теку",
                      "Скасувати", "Пробіл", "Дії з папкою", "Томи", "Копіювати", "Перемістити", "Закрити"),
}


def normalized_label(value):
    return " ".join("".join(char for char in unicodedata.normalize("NFKD", value.casefold())
                            if not unicodedata.combining(char)).split())


def compare_mobile_ink(output, reference):
    # Regions in the portrait fixture's native 1080×2408 pixels, excluding glass edges.
    regions = {
        "files.png": {"title": (141, 108, 390, 162), "breadcrumb": (105, 230, 465, 273),
                      "search": (115, 352, 410, 391), "order": (753, 352, 946, 391),
                      "filename": (123, 461, 266, 500), "search icon": (47, 344, 104, 402),
                      "file icon": (53, 478, 105, 535)},
        "sort.png": {"first sort option": (390, 1774, 690, 1823)},
    }
    before, after = [json.loads((directory / "result.json").read_text()) for directory in (reference, output)]
    assert (before["canvas"], after["canvas"]) == ("1.5", "2")
    for key in ("language", "profile", "gpu", "effects", "responsive"):
        assert before[key] == after[key], key
    origin = {"x": 0, "y": 0}
    overlap = {}
    for filename, roles in regions.items():
        masks = []
        for directory in (reference, output):
            path = directory / filename
            with Image.open(path) as shot:
                assert shot.size == (1080, 2408), (path, shot.size)
            masks.append(foreground_samples(path, origin, origin, roles, coverage=.65, local_background=True))
        for name in roles:
            a, b = [mask[name] for mask in masks]
            overlap[name] = sum(x & y for x, y in zip(a, b)) / sum(x | y for x, y in zip(a, b))
    (output / "foreground-overlap.json").write_text(json.dumps(overlap, indent=2) + "\n")
    assert min(overlap.values()) >= .94, overlap
    for directory in (reference, output):
        marks = [line.split()[3:] for line in (directory / "material.log").read_text().splitlines()
                 if line.startswith("mobile-files-symbol ")]
        assert ["48", "search", "exact"] in marks and ["48", "document", "exact"] in marks, directory


def exercise(stage, output, profile, gpu=False, language="de", path_dialog_only=False, canvas=None, effects=1):
    locale = LOCALES[language]
    by_name, newest, oldest, largest = locale.sort_options
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    home.mkdir()
    now = time.time()
    for name, age in zip(NAMES, (40, 1, 14)):
        path = home / name
        path.write_text(f"Literal filename fixture: {name}\n")
        timestamp = now - age * 24 * 3600
        os.utime(path, (timestamp, timestamp))
    config = runtime / "config/mainline-shell"
    config.mkdir(parents=True)
    (config / "settings.json").write_text(json.dumps({"theme": "daylight", "language": locale.setting, "animation": 5,
                                                       "effects": effects}))
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib),
               MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if gpu else "0",
               MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_HELPER=str(lib / "desktop.py"),
               MAINLINE_SHELL_SIZE="1120x690", WLR_HEADLESS_OUTPUTS="1", LC_ALL="C.UTF-8", LANGUAGE="en",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", GTK_USE_PORTAL="0")

    mobile = profile == "mobile"
    env["MAINLINE_SHELL_SESSION_PROFILE"] = profile
    if canvas:
        env["MAINLINE_SHELL_CANVAS_DENSITY"] = canvas
        env["MAINLINE_MATERIAL_TRACE"] = str(output / "material.log")
        env["A22X_GPU_PANES"] = "1"
        env["MAINLINE_SHELL_PROFILE"] = "1"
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

        def nodes(page=locale.files):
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
            found = matching(*locale.sort_options)
            if found and found[by_name].get_parent().get_description() == locale.sort_title:
                return found
            return None

        def capture_text(filename, *labels, crop=None, segmentation="11", subtitle=False, contrast=False):
            def heading_visible():
                capture(filename)
                screenshot = output / filename
                ocr_input = screenshot
                if crop or not mobile:
                    ocr_input = output / (screenshot.stem + "-ocr.png")
                    with Image.open(screenshot) as image:
                        frame = image.crop(crop) if crop else image
                        if subtitle:
                            # The tinted subtitle loses thin numerals when OCR segments both lines together.
                            line = ImageOps.autocontrast(frame.convert("L"))
                            ImageOps.expand(line, border=8, fill=255).save(ocr_input)
                        else:
                            # The thin strokes of small labels survive a 3x Lanczos crop; a whole frame stays 2x.
                            factor = 3 if crop else 2
                            frame = frame.resize((frame.width * factor, frame.height * factor),
                                                 Image.Resampling.LANCZOS)
                            if contrast:
                                frame = ImageOps.expand(ImageOps.autocontrast(frame.convert("L")), border=12, fill=255)
                            frame.save(ocr_input)
                ocr_env = dict(env, OMP_THREAD_LIMIT="1")

                def read_ocr(*args):
                    return subprocess.check_output(["tesseract", *args], env=ocr_env, stderr=subprocess.DEVNULL,
                                                   text=True, timeout=8)

                if subtitle and language == "uk":
                    # The numeral 3 and the Cyrillic з have nearly identical outlines. First
                    # locate the word between the two painted labels, then read it as numerals.
                    tsv = read_ocr(ocr_input, "stdout", "-l", locale.ocr, "--psm", "7", "tsv")
                    tokens = [row for row in csv.DictReader(tsv.splitlines(), delimiter="\t") if row["text"]]
                    if len(tokens) != 3 or tokens[0]["text"].casefold() != "за" or tokens[2]["text"].casefold() != "днів":
                        return None
                    left, top, width, height = (int(tokens[1][key]) for key in ("left", "top", "width", "height"))
                    digits_input = output / (screenshot.stem + "-digits.png")
                    with Image.open(ocr_input) as image:
                        digits = image.crop((left - 2, top - 2, left + width + 2, top + height + 2))
                        digits = digits.resize((digits.width * 2, digits.height * 2), Image.Resampling.LANCZOS)
                        ImageOps.expand(digits, border=12, fill=255).save(digits_input)
                    numeral = read_ocr(digits_input, "stdout", "-l", "eng", "--psm", "7", "-c",
                                       "tessedit_char_whitelist=0123456789").strip()
                    words = f'{tokens[0]["text"]} {numeral} {tokens[2]["text"]}'
                else:
                    words = read_ocr(ocr_input, "stdout", "-l", locale.ocr, "--psm", segmentation)
                (output / (screenshot.stem + ".ocr.txt")).write_text(words)
                text = normalized_label(words)
                if subtitle:
                    return text if ocr_text.matches(words, labels[0]) else None
                # Each label must be painted as often as it is listed. OCR may substitute one glyph
                # of the face (single-storey а read as о); digits and short words must still be exact.
                return text if all(ocr_text.count(words, label) >= labels.count(label) for label in labels) else None

            return wait_for(heading_visible, f"visible localized text {labels}", client)

        def box(node):
            rect = node.get_extents(Atspi.CoordType.WINDOW)
            return rect.x, rect.y, rect.width, rect.height

        def displayed_rect(node):
            state = json.loads(subprocess.check_output([lib / "mainline-desktop-control", "state"], env=env, timeout=5))
            output = state["outputs"][0]
            x, y, w, h = box(node)
            if not mobile:
                view = next(item["rect"] for item in state["windows"] if item["app"] == "org.dodaskot.MainlineShell.Files")
                x += view["x"] - output["rect"]["x"]
                y += view["y"] - output["rect"]["y"]
            return x, y, w, h, output["scale"]

        def filter_crop(node):
            x, y, w, h, scale = displayed_rect(node)
            return tuple(round(value * scale) for value in (x + 42, y + 3, x + w - 24, y + h - 3))

        def table_header_crop(first_row, search):
            left, bottom, width, _, scale = displayed_rect(first_row)
            _, search_y, _, search_height, _ = displayed_rect(search)
            top = search_y + search_height
            assert 0 <= top < bottom and width > 0, (top, bottom, width)
            return tuple(round(value * scale) for value in (left, top, left + width, bottom))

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

        def path_dialog():
            target = home / "Home folder Єнотk"
            target.mkdir()
            # A real filename that also has a catalog translation must stay literal.
            marker = target / "Edit"
            marker.write_text("Opened the literal path.\n")
            literal = f"/{target.name}"
            controls = (locale.folder_path, locale.cancel, locale.open_folder)

            def open_path():
                edit = wait_for(lambda: nodes().get(locale.edit_path), locale.edit_path, client)
                assert edit.do_action(0)

            def dialog():
                shown = nodes(locale.folder_path)
                entry = shown.get(locale.folder_path)
                if (entry and entry.get_role() == Atspi.Role.ENTRY and all(name in shown for name in controls)
                        and entry.get_state_set().contains(Atspi.StateType.EDITABLE)):
                    return shown
                return None

            def ready():
                return wait_for(dialog, f"localized path sheet with AT-SPI label {locale.folder_path}", client)

            def value():
                shown = dialog()
                return Atspi.Text.get_text(shown[locale.folder_path], 0, -1) if shown else None

            def verify_caret(path):
                shown = ready()
                entry = shown[locale.folder_path]
                assert value() == path
                assert Atspi.Text.get_caret_offset(entry) == len(path), path
                assert box(entry)[3] == (48 if mobile else 40), box(entry)
                return shown

            def capture_dialog(name):
                x, y, width, _, scale = displayed_rect(ready()[locale.folder_path])
                if mobile:
                    # The folder icon and keyboard button can make OCR merge
                    # the two labels. Read the title and field label separately.
                    title = tuple(round(value * scale) for value in (x + 35, y - 59, x + width - 50, y - 26))
                    field = tuple(round(value * scale) for value in (x, y - 26, x + min(width, 232), y - 3))
                    title_name = f"{Path(name).stem}-title.png"
                    for filename, region in ((title_name, title), (name, field)):
                        text = capture_text(filename, locale.folder_path, crop=region, segmentation="7", contrast=True)
                        assert normalized_label("Folder path") not in text, text
                    return
                labels = tuple(round(value * scale) for value in (x, y - 64, x + width, y - 3))
                text = capture_text(name, locale.folder_path, locale.folder_path, crop=labels, segmentation="6")
                assert normalized_label("Folder path") not in text, text

            if not mobile:
                edit = wait_for(lambda: nodes().get(locale.edit_path), locale.edit_path, client)
                x, y, width, height, scale = displayed_rect(edit)
                label = tuple(round(value * scale) for value in (x + 2, y + 2, x + width - 2, y + height - 2))
                capture_text("path-toolbar.png", locale.edit_short, crop=label, segmentation="7")
            open_path()
            verify_caret("/")
            assert Atspi.EditableText.set_text_contents(ready()[locale.folder_path], "/Cancelled folder")
            verify_caret("/Cancelled folder")
            capture_dialog("path-dialog-cancel.png")
            assert ready()[locale.cancel].do_action(0)
            wait_for(lambda: matching(*NAMES), "Cancel leaves the original folder open", client)
            assert not nodes().get(marker.name)

            open_path()
            verify_caret("/")
            draft = literal[:-1] if mobile else literal
            assert Atspi.EditableText.set_text_contents(ready()[locale.folder_path], draft)
            verify_caret(draft)
            rotations = []
            if mobile:
                pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
                initial = ready()
                assert locale.space in initial
                capture_dialog("path-dialog-portrait.png")
                for angle, expected in (("90", draft), ("270", literal)):
                    subprocess.run(["wlr-randr", "--output", "HEADLESS-1", "--transform", angle],
                                   env=env, check=True, timeout=5)

                    def side_keyboard():
                        shown = dialog()
                        if shown and locale.space in shown and "k" in shown:
                            field, key = box(shown[locale.folder_path]), box(shown["k"])
                            if field[0] + field[2] <= key[0] and key[0] + key[2] <= 1204 and key[1] + key[3] <= 540:
                                return shown
                        return None

                    rotated = wait_for(side_keyboard, "rotated path field and separate visible keyboard", client)
                    verify_caret(expected)
                    capture_dialog(f"path-dialog-{angle}.png")
                    rotations.append({"transform": angle, "field": box(rotated[locale.folder_path]),
                                      "keyboard_key": box(rotated["k"]), "caret": len(expected)})
                    if angle == "90":
                        tap(pointer, rotated["k"], 1204, 540)
                        wait_for(lambda: value() == literal, "real virtual key enters the literal path", client)
                        verify_caret(literal)
                subprocess.run(["wlr-randr", "--output", "HEADLESS-1", "--transform", "normal"],
                               env=env, check=True, timeout=5)
                wait_for(lambda: (shown := dialog()) and (key := shown.get("k")) and box(key)[1] > 540,
                         "portrait path keyboard restored", client)
            verify_caret(literal)
            capture_dialog("path-dialog-open.png")
            assert ready()[locale.open_folder].do_action(0)
            wait_for(lambda: nodes().get(marker.name), "Open folder reaches the real literal directory", client)
            capture("path-dialog-result.png")
            open_path()
            verify_caret(literal)
            assert ready()[locale.cancel].do_action(0)
            wait_for(lambda: nodes().get(marker.name), "Cancel from literal directory preserves that folder", client)
            return {"title_and_entry": locale.folder_path, "accessible_open_action": locale.edit_path,
                    "toolbar_label": locale.edit_short if not mobile else None,
                    "cancel": locale.cancel, "submit": locale.open_folder,
                    "literal_path": literal, "literal_marker": marker.name, "rotations": rotations}

        def gpu_presented():
            trace = (output / "files.log").read_text()
            rendered = set(re.findall(r"^shell-profile glass frame=(\d+) ", trace, re.M))
            presented = set(re.findall(r"^shell-profile presented frame=(\d+) ", trace, re.M))
            return max(map(int, rendered & presented), default=0)

        previous_gpu = 0
        if mobile:
            files = wait_for(lambda: nodes(locale.home).get(locale.files),
                             "mobile Files launcher", client)
            if gpu and canvas:
                previous_gpu = gpu_presented()
            assert files.do_action(0)
        rows = wait_for(lambda: matching(*NAMES), "literal English filenames", client)
        assert all(rows[name].get_extents(Atspi.CoordType.WINDOW).width > 0 for name in NAMES)
        if gpu:
            wait_for(lambda: "glass on the GPU:" in (output / "files.log").read_text(), "GPU material", client)
            if canvas:
                wait_for(lambda: gpu_presented() > previous_gpu, "Files GPU frame presented after opening the route", client)
        if path_dialog_only:
            result = {"profile": profile, "language": language, "path_dialog": path_dialog()}
            (output / "result.json").write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n")
            print(json.dumps(result, ensure_ascii=False), flush=True)
            return

        toolbar = (locale.search, locale.sort_title)
        if mobile:
            capture_text("files.png", locale.home_folder, by_name)
        else:
            toolbar = (locale.home_folder, *toolbar)
            first_row = min((rows[name] for name in NAMES), key=lambda row: box(row)[1])
            search = wait_for(lambda: nodes().get(locale.search), "Files search above the table", client)
            header_crop = table_header_crop(first_row, search)
            header_text = capture_text("files.png", locale.modified, crop=header_crop, segmentation="7")
            assert "modified" not in header_text.split(), header_text
            if language == "de":
                wait_for(lambda: matching(*GERMAN_CAPTION), "German caption buttons", client)
        initial = wait_for(lambda: matching(*NAMES, *toolbar), "localized Files controls alongside literal filenames", client)

        def filter_option(value):
            name = f"{locale.modified} · {value}"
            return wait_for(lambda: nodes(locale.filters).get(name), name, client)

        def dated_files(*expected):
            found = nodes()
            return found if locale.search in found and set(NAMES).intersection(found) == set(expected) else None

        assert initial[locale.search].do_action(0)
        date_readings = []
        for index, value in enumerate(locale.dates):
            option = filter_option(value)
            assert option.get_name() == f"{locale.modified} · {value}"
            assert box(option)[2] > 0 and box(option)[3] > 0
            crop = filter_crop(option)
            if mobile and index in (1, 2):
                left, top, right, bottom = crop
                width, height = right - left, bottom - top
                heading = (left + round(.05 * width), top, right, top + height // 2)
                line = (left + round(.05 * width), top + round(.54 * height),
                        left + width // 2, top + round(.91 * height))
                capture_text(f"modified-{index}-heading.png", locale.modified, crop=heading, segmentation="7")
                date_readings.append(capture_text(f"modified-{index}.png", value, crop=line,
                                                  segmentation="7", subtitle=True))
            else:
                capture_text(f"modified-{index}.png", locale.modified, value, crop=crop, segmentation="6")
            if index < len(locale.dates) - 1:
                assert option.do_action(0)
        if mobile:
            seven, thirty = date_readings
            assert not ocr_text.matches(seven, locale.dates[1].replace("7", "70"))
            assert not ocr_text.matches(seven, locale.dates[1].replace("7", "1"))
            assert not ocr_text.matches(seven, locale.dates[2])
            assert not ocr_text.matches(thirty, locale.dates[1])
        assert nodes(locale.filters)[locale.apply].do_action(0)
        monthly = wait_for(lambda: dated_files(*NAMES[1:]), "only the 30-day literal filenames", client)
        capture("files-last-thirty-days.png")
        assert monthly[locale.search].do_action(0)
        assert filter_option(locale.dates[2]).do_action(0)
        assert filter_option(locale.dates[0]).do_action(0)
        filter_option(locale.dates[1])
        assert nodes(locale.filters)[locale.apply].do_action(0)
        filtered = wait_for(lambda: dated_files(NAMES[1]), "only the 7-day literal filename", client)
        capture("files-last-seven-days.png")
        assert filtered[locale.search].do_action(0)
        filter_option(locale.dates[1])
        assert nodes(locale.filters)[locale.clear].do_action(0)
        filter_option(locale.dates[0])
        assert nodes(locale.filters)[locale.apply].do_action(0)
        initial = wait_for(lambda: matching(*NAMES, *toolbar), "all literal filenames after clearing filters", client)
        sort = initial.get(locale.sort_title)
        assert sort and sort.do_action(0), "Open the Files sort menu"
        menu = wait_for(sort_menu, "localized sort menu title and all four options", client)
        assert not {"By name", "Newest first", "Oldest first", "Largest first"}.intersection(menu)
        capture_text("sort.png", locale.sort_title)
        responsive = None
        if mobile:
            pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
            portrait = wait_for(lambda: menu_boxes(locale.sort_options, 1), "48 lp portrait sort options", client)
            assert portrait[0][2] >= 480, portrait
            subprocess.run(["wlr-randr", "--output", "HEADLESS-1", "--transform", "90"],
                           env=env, check=True, timeout=5)
            landscape = wait_for(lambda: menu_boxes(locale.sort_options, 2), "48 lp landscape sort options in two columns", client)
            span = max(x + w for x, y, w, h in landscape) - min(item[0] for item in landscape)
            assert span >= 640, landscape
            capture_text("sort-rotated.png", locale.sort_title)
            tap(pointer, nodes()[largest], 1204, 540)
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
            tap(pointer, ordered[locale.sort_title], 1204, 540)
            wait_for(lambda: menu_boxes(locale.sort_options, 2), "reopened landscape sort", client)
            subprocess.run(["wlr-randr", "--output", "HEADLESS-1", "--transform", "normal"],
                           env=env, check=True, timeout=5)
            wait_for(lambda: menu_boxes(locale.sort_options, 1), "sort after returning to portrait", client)
            menu = wait_for(sort_menu, "sort menu after returning to portrait", client)
            capture_text("sort-portrait-return.png", locale.sort_title)
            responsive = {"sort_portrait": portrait, "sort_landscape": landscape, "landscape_list_width": list_width}
        expected_orders = {
            newest: sorted(NAMES, key=lambda name: (home / name).stat().st_mtime_ns, reverse=True),
            oldest: sorted(NAMES, key=lambda name: (home / name).stat().st_mtime_ns),
            largest: sorted(NAMES, key=lambda name: (home / name).stat().st_size, reverse=True),
            by_name: sorted(NAMES),
        }

        def ordered_rows(expected):
            rows = matching(*NAMES, *toolbar)
            if rows and sorted(NAMES, key=lambda name: box(rows[name])[1]) == expected:
                return rows
            return None

        for choice, expected in expected_orders.items():
            assert menu[choice].do_action(0), choice
            rows = wait_for(lambda: ordered_rows(expected), f"literal filenames ordered by {choice}", client)
            if choice != by_name:
                assert rows[locale.sort_title].do_action(0)
                menu = wait_for(sort_menu, "reopened sort menu", client)
        def activate_menu_control(node):
            if mobile:
                tap(pointer, node, 540, 1204)
            else:
                assert node.do_action(0)

        def dismiss_context(menu):
            if mobile:
                activate_menu_control(menu[locale.close])
                return
            assert locale.close not in menu
            state = json.loads(subprocess.check_output([lib / "mainline-desktop-control", "state"], env=env, timeout=5))
            output_rect = state["outputs"][0]["rect"]
            window_rect = next(item["rect"] for item in state["windows"]
                               if item["app"] == "org.dodaskot.MainlineShell.Files")
            with closing(VirtualPointer(runtime, env)) as mouse:
                x = window_rect["x"] - output_rect["x"] + 24
                y = window_rect["y"] - output_rect["y"] + 85
                mouse.send(f'move {x} {y} {output_rect["width"]} {output_rect["height"]}')
                mouse.send("press")
                mouse.send("release")

        close_control = (locale.close,) if mobile else ()
        assert locale.folder_actions in rows
        activate_menu_control(rows[locale.folder_actions])
        folder = wait_for(lambda: matching(locale.volumes, locale.edit_path, *close_control),
                          "localized folder actions", client)
        if mobile:
            assert box(folder[locale.volumes])[3] == 48
        if mobile and language == "de":
            folder_sizes = ("Neue Textdatei", "Alle auswählen", "Aktualisieren")
            assert {box(folder[name])[3] for name in folder_sizes} == {48}
        visible_folder_labels = (locale.folder_actions, locale.volumes) if mobile and language == "de" else (locale.volumes,)
        capture_text("folder-actions.png", *visible_folder_labels)
        dismiss_context(nodes())

        def file_context_action():
            # The pointer release and the return to Files are separate
            # events. Locate the row action in the restored Files view.
            found = matching(*NAMES, locale.sort_title)
            if found:
                return next(((name, node) for name, node in found.items()
                             if name.endswith(NAMES[0]) and name != NAMES[0]
                             and node.get_role() == Atspi.Role.PUSH_BUTTON), None)
            return None

        context_name, context_button = wait_for(file_context_action, "file actions after closing folder actions", client)
        if mobile:
            assert box(context_button)[2:] == (48, 48)
        activate_menu_control(context_button)
        context = wait_for(lambda: matching(locale.copy, locale.move, *close_control), "localized file context actions", client)
        if mobile and effects == 2:
            # Maximum's highlights enter the wide OCR segmentation. Read each painted row inside its rim.
            for name, label in (("copy", locale.copy), ("move", locale.move)):
                x, y, w, h, scale = displayed_rect(context[label])
                crop = tuple(round(v * scale) for v in (x + w / 4, y + 8, x + 3 * w / 4, y + h - 8))
                capture_text(f"file-context-{name}.png", label, crop=crop, segmentation="7")
            capture("file-context.png")
        else:
            capture_text("file-context.png", locale.copy, locale.move)
        if mobile and language == "de":
            assert {box(context[name])[3] for name in ("Auswählen", locale.copy, locale.move)} == {48}
            tap(pointer, context["Auswählen"], 540, 1204)
            selected = wait_for(lambda: matching("Abbrechen", locale.copy, locale.folder_actions),
                                "file selection controls", client)
            capture("selection.png")
            tap(pointer, selected[locale.folder_actions], 540, 1204)
            selection_actions = wait_for(lambda: matching("Archivieren", "Abbrechen", "Schließen"), "selection actions", client)
            assert box(selection_actions["Archivieren"])[3] == 48
            capture("selection-actions.png")
            tap(pointer, selection_actions["Abbrechen"], 540, 1204)
            normal = wait_for(lambda: matching(*NAMES, locale.sort_title, context_name), "cleared file selection", client)
            capture("files-before-copy.png")
            tap(pointer, normal[context_name], 540, 1204)
            to_copy = wait_for(lambda: matching(locale.copy), "copy action", client)
            tap(pointer, to_copy[locale.copy], 540, 1204)
            wait_for(lambda: matching(*NAMES, locale.sort_title), "returned to file list after Copy", client)
            with Image.open(output / "files-before-copy.png") as base:
                before = base.getpixel((310, 2050))

            def toast_visible():
                capture("copy-toast.png")
                with Image.open(output / "copy-toast.png") as image:
                    pixel = image.getpixel((310, 2050))
                return sum(abs(a - b) for a, b in zip(pixel[:3], before[:3])) > 55

            wait_for(toast_visible, "a visible file copy toast in the reflowed list", client)
        else:
            dismiss_context(context)
        wait_for(lambda: matching(*NAMES, locale.sort_title), "literal filenames after menu actions", client)
        for name in NAMES:
            assert (home / name).read_text() == f"Literal filename fixture: {name}\n"
        result = {"profile": profile, "language": language, "gpu": gpu, "toolbar": toolbar,
                  "sort_title": locale.sort_title, "sort_options": locale.sort_options, "applied_orders": expected_orders,
                  "modified": locale.modified, "date_options": locale.dates, "seven_days_matches": [NAMES[1]],
                  "thirty_days_matches": list(NAMES[1:]),
                  "literal_filenames": list(NAMES), "responsive": responsive, "path_dialog": path_dialog(),
                  "menu_labels": [locale.folder_actions, locale.volumes, locale.copy, locale.move]}
        if canvas:
            density_log = "canvas density 2.0x (MAINLINE_SHELL_CANVAS_DENSITY)"
            assert (density_log in (output / "files.log").read_text()) == (canvas == "2")
            result["canvas"] = canvas
            result["effects"] = effects
        if not mobile:
            result["table_header"] = {"crop": header_crop, "normalized_ocr": header_text}
        (output / "result.json").write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n")
        print(json.dumps(result, ensure_ascii=False), flush=True)


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--profile", choices=("desktop", "mobile"), default="desktop")
    parser.add_argument("--language", choices=LOCALES, default="de")
    parser.add_argument("--gpu", action="store_true", help="run the same GUI assertions with the GPU helper")
    parser.add_argument("--path-dialog-only", action="store_true", help="run only the localized folder path dialog")
    parser.add_argument("--mobile-canvas", choices=("1.5", "2"), help="set the internal mobile render canvas scale")
    parser.add_argument("--mobile-density-reference", type=Path, help="compare portrait ink with a 1.5× canvas run")
    parser.add_argument("--mobile-maximum", action="store_true", help="exercise the Maximum glass material")
    args = parser.parse_args()
    if (args.mobile_canvas or args.mobile_maximum) and args.profile != "mobile":
        parser.error("mobile rendering options require --profile mobile")
    if args.mobile_density_reference and (args.mobile_canvas != "2" or args.path_dialog_only):
        parser.error("--mobile-density-reference requires a full --mobile-canvas 2 run")
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.profile, args.gpu, args.language, args.path_dialog_only,
             args.mobile_canvas, 2 if args.mobile_maximum else 1)
    if args.mobile_density_reference:
        compare_mobile_ink(args.artifacts, args.mobile_density_reference)
