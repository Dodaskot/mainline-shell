#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Open the localized desktop Files sort menu with a real pointer and read only painted frames.

This test deliberately avoids AT-SPI. Every target is located by OCR of the
frame that the native compositor actually composited, every action is a
virtual pointer motion/press/release, and every result is read back from the
next composited frame. It is the independent visual counterpart of
test_desktop_files_locale.py, whose AT-SPI assertions remain separate.
"""
import argparse
from contextlib import ExitStack, closing
from dataclasses import dataclass
import csv
from difflib import SequenceMatcher
import hashlib
import io
import json
import os
from pathlib import Path
import statistics
import subprocess
import time
import unicodedata

from PIL import Image, ImageOps

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


NAMES = ("Home folder", "Search in folder", "By name")
AGES_DAYS = (40, 1, 14)
FILES_APP = "org.dodaskot.MainlineShell.Files"
OCR_SCALE = 2
# OCR of small UI text may substitute one glyph (ß→B, ä→d). Require near-identity of the
# whole phrase; unrelated labels of either language score far lower.
MATCH_RATIO = .85


@dataclass(frozen=True)
class SortLocale:
    setting: int
    ocr: str
    modified: str
    sort_title: str
    sort_options: tuple[str, str, str, str]
    search: str


LOCALES = {
    "de": SortLocale(2, "deu+eng", "Geändert", "Sortieren nach",
                     ("Nach Name", "Neueste zuerst", "Älteste zuerst", "Größte zuerst"), "Im Ordner suchen"),
    "uk": SortLocale(1, "ukr+eng", "Дата зміни", "Сортувати за",
                     ("За назвою", "Спочатку новіші", "Спочатку старіші", "Спочатку більші"), "Пошук у папці"),
    "en": SortLocale(0, "eng", "Modified", "Sort by",
                     ("By name", "Newest first", "Oldest first", "Largest first"), "Search in folder"),
}
ENGLISH = LOCALES["en"]


def normalized(value):
    return " ".join("".join(char for char in unicodedata.normalize("NFKD", value.casefold())
                            if not unicodedata.combining(char) and (char.isalnum() or char.isspace())).split())


# Mixed-script OCR may emit a Latin lookalike for a Cyrillic glyph ("за" read as "sa").
# Compare a shared skeleton so that substitution counts as one glyph error, not two.
SKELETON = str.maketrans("аеорсхуікмнтвз", "aeopcxyikmhtbs")


def similar(candidate, target):
    return SequenceMatcher(None, candidate.translate(SKELETON), target.translate(SKELETON)).ratio()


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


DARK_TEXT = 120


def ocr_lines(image_path, language, crop=None, psm="11", env=None, mode=None, scale=OCR_SCALE):
    """Return OCR text lines with their bounding boxes in frame pixels."""
    with Image.open(image_path) as image:
        frame = image.convert("RGB").crop(crop) if crop else image.convert("RGB")
        if mode == "invert":
            # Light text on the accent-filled selected option reads as dark text once inverted.
            frame = ImageOps.invert(frame.convert("L")).convert("RGB")
        elif mode == "dark":
            # Keep only dark foreground text. Rows dimmed behind a translucent sheet are lighter
            # and would otherwise merge with the sheet labels drawn over them.
            frame = frame.convert("L").point(lambda value: 0 if value < DARK_TEXT else 255).convert("RGB")
        enlarged = frame.resize((frame.width * scale, frame.height * scale), Image.Resampling.BICUBIC)
        buffer = io.BytesIO()
        enlarged.save(buffer, format="PNG")
    tsv = subprocess.run(["tesseract", "stdin", "stdout", "-l", language, "--psm", psm, "tsv"],
                         input=buffer.getvalue(), capture_output=True, timeout=20,
                         env=dict(env or os.environ, OMP_THREAD_LIMIT="1"), check=True).stdout.decode()
    left, top = (crop[0], crop[1]) if crop else (0, 0)
    lines = {}
    for row in csv.DictReader(io.StringIO(tsv), delimiter="\t", quoting=csv.QUOTE_NONE):
        text = (row.get("text") or "").strip()
        if row.get("level") != "5" or not text:
            continue
        key = (row["block_num"], row["par_num"], row["line_num"])
        x, y = int(row["left"]) / scale + left, int(row["top"]) / scale + top
        w, h = int(row["width"]) / scale, int(row["height"]) / scale
        lines.setdefault(key, []).append({"text": text, "box": [x, y, w, h], "conf": float(row["conf"])})
    result = []
    for words in lines.values():
        x0 = min(word["box"][0] for word in words)
        y0 = min(word["box"][1] for word in words)
        x1 = max(word["box"][0] + word["box"][2] for word in words)
        y1 = max(word["box"][1] + word["box"][3] for word in words)
        result.append({"text": " ".join(word["text"] for word in words), "box": [x0, y0, x1 - x0, y1 - y0],
                       "words": words})
    return sorted(result, key=lambda line: (line["box"][1], line["box"][0]))


def find_all(lines, phrase):
    """Return the tight boxes of every run of consecutive words that reads as phrase, top first."""
    target = normalized(phrase).split()
    boxes = []
    for line in lines:
        words = line["words"]
        tokens = [normalized(word["text"]) for word in words]
        for start in range(len(tokens) - len(target) + 1):
            candidate = " ".join(tokens[start:start + len(target)])
            if similar(candidate, " ".join(target)) >= MATCH_RATIO:
                chosen = words[start:start + len(target)]
                x0 = min(word["box"][0] for word in chosen)
                y0 = min(word["box"][1] for word in chosen)
                x1 = max(word["box"][0] + word["box"][2] for word in chosen)
                y1 = max(word["box"][1] + word["box"][3] for word in chosen)
                boxes.append([x0, y0, x1 - x0, y1 - y0])
    return sorted(boxes, key=lambda box: (box[1], box[0]))


def find_phrase(lines, phrase, below=None):
    return next((box for box in find_all(lines, phrase) if below is None or box[1] > below), None)


def exercise(stage, output, language, expect, receipt):
    locale = LOCALES[language]
    expected = LOCALES[expect]
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    home.mkdir()
    now = time.time()
    for name, age in zip(NAMES, AGES_DAYS):
        path = home / name
        path.write_text(f"Literal filename fixture: {name}\n")
        timestamp = now - age * 24 * 3600
        os.utime(path, (timestamp, timestamp))
    config = runtime / "config/mainline-shell"
    config.mkdir(parents=True)
    (config / "settings.json").write_text(json.dumps({"theme": "daylight", "language": locale.setting, "animation": 5}))
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_GPU="0",
               MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_HELPER=str(lib / "desktop.py"),
               MAINLINE_SHELL_SIZE="1120x690", WLR_HEADLESS_OUTPUTS="1", LC_ALL="C.UTF-8", LANGUAGE="en",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", GTK_USE_PORTAL="0",
               MAINLINE_SHELL_SESSION_PROFILE="desktop")
    receipt.update(language=language, expected_locale=expect, ocr_language=expected.ocr,
                   fixture={name: {"age_days": age, "bytes": (home / name).stat().st_size,
                                   "mtime_ns": (home / name).stat().st_mtime_ns}
                            for name, age in zip(NAMES, AGES_DAYS)},
                   at_spi="not queried: no Atspi import, no accessible actions", actions=[])
    began = time.monotonic()

    def step(kind, **details):
        entry = {"t_ms": round((time.monotonic() - began) * 1000), "kind": kind, **details}
        receipt["actions"].append(entry)
        return entry

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, output / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                                          "native Files output", compositor)
        client = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "files"],
                                             env, output / "files.log"))

        def state():
            return json.loads(subprocess.check_output([lib / "mainline-desktop-control", "state"], env=env, timeout=5))

        def files_window():
            current = state()
            window = next((item for item in current["windows"] if item["app"] == FILES_APP), None)
            return (current["outputs"][0], window) if window else None

        out, window = wait_for(files_window, "Files toplevel in compositor state", client, timeout=20)
        scale = out["scale"]
        layout = (out["rect"]["width"], out["rect"]["height"])
        receipt["output"] = {"name": out.get("name"), "rect": out["rect"], "scale": scale}
        receipt["window"] = window["rect"]
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        counter = iter(range(1, 100))

        def capture(name):
            path = output / f"{next(counter):02d}-{name}.png"
            subprocess.run(["grim", "-l", "1", path], env=env, check=True, timeout=5)
            return path

        def window_crop():
            rect = files_window()[1]["rect"]
            x = (rect["x"] - out["rect"]["x"]) * scale
            y = (rect["y"] - out["rect"]["y"]) * scale
            return tuple(round(value) for value in (x, y, x + rect["width"] * scale, y + rect["height"] * scale))

        def name_column():
            # The name column between the places sidebar and the date column, read as one block.
            x0, y0, x1, y1 = window_crop()
            return (round(x0 + (x1 - x0) * .2), y0, round(x0 + (x1 - x0) * .6), y1)

        def read(name, check, description, psm="11", timeout=15, menu=False, rows=False):
            def attempt():
                path = capture(name)
                lines = ocr_lines(path, expected.ocr, crop=window_crop(), psm=psm, env=env)
                if rows:
                    # Sparse OCR can drop one short row; a block pass over the name column reads it.
                    lines += [dict(line, mode="name-column") for line in
                              ocr_lines(path, expected.ocr, crop=name_column(), psm="6", env=env)]
                if menu:
                    lines += [dict(line, mode="dark") for line in
                              ocr_lines(path, expected.ocr, crop=window_crop(), psm=psm, env=env, mode="dark")]
                    lines += sheet_title(path, lines)
                    lines += option_bands(path, lines)
                found = check(lines)
                if not found:
                    # Keep only the newest rejected frame and its OCR for diagnosis.
                    rejected = output / f"{name}-last-rejected.png"
                    path.replace(rejected)
                    rejected.with_suffix(".ocr.json").write_text(json.dumps(lines, indent=1, ensure_ascii=False) + "\n")
                    return None
                path.with_suffix(".ocr.json").write_text(json.dumps(lines, indent=1, ensure_ascii=False) + "\n")
                return path, lines, found
            return wait_for(attempt, description, client, timeout=timeout)

        def sheet_title(path, lines):
            """Read the sort sheet's title as one line cropped to the sheet itself.

            The title shares its row with a file row that stays readable behind the
            modal scrim, and sparse OCR joins both into one line ("B Byname ¢;ivieren
            nach"). The painted options give the sheet's centre column and row pitch;
            the sheet's own fill, which differs from the dimmed page around it, gives
            its left and right edges. The band from the sheet top to the first option is
            then read alone as a single line. It is still OCR of the composited frame."""
            boxes = [box for option in expected.sort_options for box in find_all(lines, option)]
            if len(boxes) < 2:
                return []
            # A literal filename may equal an option ("By name"); it is not on the sheet's centre column.
            column = statistics.median(box[0] + box[2] / 2 for box in boxes)
            centers = sorted({round(box[1] + box[3] / 2) for box in boxes
                              if abs(box[0] + box[2] / 2 - column) < 40})
            steps = [b - a for a, b in zip(centers, centers[1:]) if b - a > 8]
            if not steps:
                return []
            pitch, first = min(steps), centers[0]
            gap = round(first - .6 * pitch)  # sheet fill between the title and the first option
            with Image.open(path) as image:
                frame = image.convert("RGB")
                x0 = round(column)
                if not (0 < gap < frame.height and 0 < x0 < frame.width):
                    return []
                fill = tuple(statistics.median(frame.getpixel((x, gap))[c] for x in range(x0 - 8, x0 + 9))
                             for c in range(3))

                def edge(direction):
                    run = 0
                    for x in range(x0, 0 if direction < 0 else frame.width - 1, direction):
                        pixel = frame.getpixel((x, gap))
                        run = run + 1 if sum((a - b) ** 2 for a, b in zip(pixel, fill)) ** .5 > 18 else 0
                        if run == 3:
                            return x - 2 * direction
                    return None

                left, right = edge(-1), edge(1)
            if left is None or right is None or right - left < 4 * pitch:
                return []
            band = (left + 3, round(first - 1.5 * pitch), right - 3, round(first - .55 * pitch))
            return [dict(line, band=list(band), mode="sheet-title")
                    for line in ocr_lines(path, expected.ocr, crop=band, psm="7", env=env, scale=3)]

        def option_bands(path, lines):
            """Read menu rows that sparse OCR skipped, such as light text on the selected accent pill.

            The rows are evenly spaced below the painted menu title, so every unread slot
            of that pitch under the title is cropped as one line and read inverted. The
            result is still OCR of the composited frame."""
            title = find_phrase(lines, expected.sort_title)
            found = [box for option in expected.sort_options if (box := find_phrase(lines, option))]
            if not title or len(found) < 2:
                return []
            centers = sorted(box[1] + box[3] / 2 for box in found)
            pitch = min(b - a for a, b in zip(centers, centers[1:]))
            left = min(box[0] for box in found) - 140
            right = max(box[0] + box[2] for box in found) + 140
            missing = len(expected.sort_options) - len(found)
            top, bottom = title[1] + title[3], centers[-1] + missing * pitch + pitch / 2
            slots = [y for k in range(-len(expected.sort_options), len(expected.sort_options) + 1)
                     if top < (y := centers[0] + k * pitch) < bottom
                     and all(abs(y - other) > pitch / 2 for other in centers)]
            extra = []
            for y in slots:
                band = (round(left), round(y - pitch / 2 + 2), round(right), round(y + pitch / 2 - 2))
                for line in ocr_lines(path, expected.ocr, crop=band, psm="7", env=env, mode="invert"):
                    extra.append(dict(line, band=list(band), mode="invert"))
            return extra

        def click(box, label):
            x, y, w, h = box
            # OCR boxes are frame pixels; the virtual pointer takes layout coordinates.
            lx = round(out["rect"]["x"] + (x + w / 2) / scale)
            ly = round(out["rect"]["y"] + (y + h / 2) / scale)
            pointer.send(f"move {lx - out['rect']['x']} {ly - out['rect']['y']} {layout[0]} {layout[1]}")
            pointer.send("press")
            pointer.send("release")
            step("pointer-click", target=label, ocr_box=[round(v, 1) for v in box], layout_point=[lx, ly])

        def row_order(lines, below):
            # Literal filenames may equal English UI labels, so rows are only read under the toolbar.
            found = {name: find_phrase(lines, name, below) for name in NAMES}
            if not all(found.values()):
                return None
            return sorted(NAMES, key=lambda name: found[name][1]), found

        # (a) The initial painted table: localized Modified heading beside literal English filenames.
        def table(lines):
            # Geometry comes from the language that was set; the assertions below use the expected one.
            search = find_phrase(lines, locale.search)
            order = search and row_order(lines, search[1] + search[3])
            return (order, search) if order else None

        frame, lines, ((order, rows), search) = read("files", table, "painted Files table with literal filenames",
                                                     rows=True)
        step("frame", png=frame.name, sha256=sha256(frame), rows=order,
             search_box=[round(v, 1) for v in search])
        crop = window_crop()
        first_row_top = min(box[1] for box in rows.values())
        band_top, band_bottom = search[1] + search[3] + 4, first_row_top - 3
        assert band_top < band_bottom, (search, rows)
        # The header row is the painted strip between the toolbar and the first file row.
        # Read it twice: words of the whole-window sparse OCR inside that strip, and a
        # single-line OCR of the strip cropped to the file column (the sidebar excluded).
        header_words = [word["text"] for line in lines for word in line["words"]
                        if band_top <= word["box"][1] + word["box"][3] / 2 <= band_bottom
                        and word["box"][0] >= search[0] - 40]
        header_band = (round(search[0] - 40), round(band_top), crop[2] - 8, round(band_bottom))
        band = ocr_lines(frame, expected.ocr, crop=header_band, psm="7", env=env)
        band_text = " ".join(line["text"] for line in band)
        readings = {"window_sparse": " ".join(header_words), "band_single_line": band_text}
        def reads_as(phrase, text):
            return bool(find_phrase([{"words": [{"text": word, "box": [0, 0, 0, 0]} for word in text.split()]}], phrase))

        modified_found = any(reads_as(expected.modified, text) for text in readings.values())
        english_found = expect != "en" and any(reads_as(ENGLISH.modified, text) for text in readings.values())
        header_text = readings["window_sparse"]
        step("table-header", png=frame.name, band=list(header_band), ocr=readings,
             localized_modified=modified_found, english_modified=english_found)
        assert modified_found, f"painted header lacks {expected.modified!r}: {readings!r}"
        assert not english_found, f"English Modified remains in the painted header: {readings!r}"
        assert order == sorted(NAMES), order

        # (b) Click the sort button. Its visible text is the current option, possibly truncated.
        current_word = normalized(expected.sort_options[0]).split()[0]

        def toolbar_row(box):
            x, y, w, h = box
            return abs((y + h / 2) - (search[1] + search[3] / 2)) < 14 and x > search[0] + search[2]

        def sort_button(lines, frame):
            def match(lines):
                for line in lines:
                    for word in line["words"]:
                        shown = normalized(word["text"])
                        # The button shows the current order, often ellipsized ("Nach N…", "Neuest…").
                        # Compare its first word with the same-length prefix of the expected word.
                        prefix = current_word[:max(len(shown), 1)]
                        alike = len(shown) >= min(3, len(current_word)) and \
                            similar(shown[:len(prefix)], prefix) >= .6
                        if toolbar_row(word["box"]) and alike:
                            return list(word["box"]), word["text"]
                return None

            found = match(lines)
            if found:
                return found
            # A two-letter first word can lose both glyphs to the face in a whole-window read
            # ("За назв…" as "30 назв…"). Read each toolbar line right of the search field again
            # on its own, as one line in the UI language only, and apply the same rule.
            for line in lines:
                if toolbar_row(line["box"]):
                    x, y, w, h = line["box"]
                    band = (round(x - 6), round(y - 6), round(x + w + 6), round(y + h + 6))
                    found = match(ocr_lines(frame, ui_language, crop=band, psm="7", env=env, scale=3))
                    if found:
                        return found
            return None

        ui_language = expected.ocr.split("+")[0]
        button, button_text = sort_button(lines, frame) or (None, None)
        assert button, f"no visible sort button text starting with {current_word!r} right of {expected.search!r}"
        step("locate", target="sort button", ocr_text=button_text, ocr_box=[round(v, 1) for v in button])
        menu_check = lambda lines: (find_phrase(lines, expected.sort_title)
                                    and all(find_phrase(lines, option) for option in expected.sort_options))

        def open_menu(name):
            click(button, f"sort button ({button_text})")
            menu, menu_lines, _ = read(name, menu_check, f"painted sort menu {expected.sort_title!r} with four options",
                                       menu=True)
            boxes = {option: find_phrase(menu_lines, option) for option in expected.sort_options}
            # "By name" is also a literal filename behind the scrim, so it is not a UI-language witness.
            english = [option for option in ENGLISH.sort_options[1:] + (ENGLISH.sort_title,)
                       if expect != "en" and find_phrase(menu_lines, option)]
            step("frame", png=menu.name, sha256=sha256(menu), title=expected.sort_title,
                 options={option: [round(v, 1) for v in box] for option, box in boxes.items()},
                 english_menu_labels=english)
            assert not english, english
            return boxes

        expected_orders = {
            expected.sort_options[1]: sorted(NAMES, key=lambda name: (home / name).stat().st_mtime_ns, reverse=True),
            expected.sort_options[2]: sorted(NAMES, key=lambda name: (home / name).stat().st_mtime_ns),
            expected.sort_options[3]: sorted(NAMES, key=lambda name: (home / name).stat().st_size, reverse=True),
            expected.sort_options[0]: sorted(NAMES),
        }
        applied = {}
        for index, (choice, order) in enumerate(expected_orders.items()):
            boxes = open_menu(f"sort-menu-{index}")
            # (c) Choose an order by pointer and read the reordered literal rows from the frame.
            click(boxes[choice], choice)
            choice_word = normalized(choice).split()[0]

            current_word = choice_word

            def reordered(lines):
                result = row_order(lines, search[1] + search[3])
                if not result or result[0] != order or menu_check(lines):
                    return None
                return result

            frame, lines, (shown, _) = read(f"sorted-{index}", reordered, f"literal rows ordered by {choice!r}",
                                            rows=True)
            label = sort_button(lines, frame)
            step("frame", png=frame.name, sha256=sha256(frame), choice=choice, rows=shown,
                 sort_button_text=label[1] if label else None)
            for name in NAMES:
                assert (home / name).read_text() == f"Literal filename fixture: {name}\n"
            applied[choice] = shown
            assert label, f"no painted sort button reading {choice_word!r} after choosing {choice!r}"
            button, button_text = label
        receipt["applied_orders"] = applied
        receipt["table_header_ocr"] = header_text
        receipt["pass"] = True


def stage_hashes(stage):
    lib = stage / "lib/mainline-shell"
    return {str(path.relative_to(stage)): sha256(path)
            for path in (stage / "bin/mainline-shell", lib / "mainline-shell", lib / "mainline-compositor",
                         lib / "mainline-desktop-control", lib / "desktop.py", lib / "files.py")
            if path.exists()}


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--language", choices=LOCALES, default="de", help="language set in Settings")
    parser.add_argument("--expect", choices=LOCALES,
                        help="locale whose labels must be painted; differs from --language for a negative control")
    parser.add_argument("--source-rev", help="commit the stage was built from, recorded in the receipt")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    stage = args.stage.resolve()
    receipt = {"pass": False, "source_rev": args.source_rev, "stage": str(stage), "stage_sha256": stage_hashes(stage)}
    try:
        exercise(stage, args.artifacts.resolve(), args.language, args.expect or args.language, receipt)
    except Exception as error:
        receipt["error"] = f"{type(error).__name__}: {error}"
        raise
    finally:
        (args.artifacts / "receipt.json").write_text(json.dumps(receipt, indent=2, ensure_ascii=False) + "\n")
    print(json.dumps({key: receipt[key] for key in ("pass", "language", "expected_locale", "applied_orders")},
                     ensure_ascii=False), flush=True)
