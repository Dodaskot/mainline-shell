#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Apply every public theme in desktop Settings with a real pointer, located only from painted frames.

The test uses no AT-SPI. Click targets come from Tesseract word boxes in
grim captures of the private native compositor, mapped back to layout
coordinates through the Settings window rectangle reported by
mainline-desktop-control. Every theme change is confirmed by the saved
settings file and by the painted palette.
"""
import argparse
from contextlib import ExitStack, closing
import csv
from difflib import SequenceMatcher
import hashlib
import io
import json
import os
from pathlib import Path
import statistics
import subprocess
import sys
import time

from PIL import Image, ImageOps

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


SETTINGS_APP = "org.dodaskot.MainlineShell.Settings"
FIXTURE_APP = "org.example.ThemeBackdrop"
# A neutral mid-grey lower client: transparent rounded corners show it,
# black or square corners do not.
FIXTURE_RGB = (0.5, 0.5, 0.5)
GROUPS = ("Connections", "Appearance", "Screen", "Sound")
THEMES = {"Daylight": "daylight", "Graphite": "graphite", "Aurora": "aurora", "AMOLED": "amoled"}
# Reference values from ui/theme.h for the same public themes.
PALETTES = {
    "daylight": {"bg": 0xf7f4fd, "panel": 0xfefdff, "text": 0x1c1c2e, "accent": 0x4a41e4},
    "graphite": {"bg": 0x0e1013, "panel": 0x191c21, "text": 0xf4f5f7, "accent": 0xff9a4b},
    "aurora": {"bg": 0x080f1f, "panel": 0x1f283d, "text": 0xf0f6fc, "accent": 0x4ae6d6},
    "amoled": {"bg": 0x000000, "panel": 0x0e0e0e, "text": 0xf5f5f5, "accent": 0x4ae6d6},
}
MODES = {
    "qhd": ("2560x1440", "normal", "1"),
    "portrait": ("1920x1080", "90", "1.25"),
}
# Floating windows large enough to paint all four cards and the Apply row
# without scrolling. The QHD window shows the category column beside the
# page; the portrait width is below 760 lp, so its pages stand alone.
SIZES = {"qhd": "1120x760", "portrait": "600x1100"}
OCR_TIMEOUT = 40


def fixture():
    import gi
    gi.require_version("Gtk", "3.0")
    from gi.repository import GLib, Gtk

    GLib.set_prgname(FIXTURE_APP)
    window = Gtk.Window(title="Theme backdrop")
    window.set_decorated(False)
    area = Gtk.DrawingArea()
    window.add(area)

    def draw(widget, context):
        context.set_source_rgb(*FIXTURE_RGB)
        context.paint()

    area.connect("draw", draw)
    window.connect("destroy", Gtk.main_quit)
    window.show_all()
    window.maximize()
    Gtk.main()


def rgb(value):
    return (value >> 16 & 255, value >> 8 & 255, value & 255)


def channel_linear(value):
    value /= 255
    return value / 12.92 if value <= 0.04045 else ((value + 0.055) / 1.055) ** 2.4


def luminance(color):
    red, green, blue = (channel_linear(channel) for channel in color[:3])
    return 0.2126 * red + 0.7152 * green + 0.0722 * blue


def contrast_ratio(first, second):
    high, low = sorted((luminance(first), luminance(second)), reverse=True)
    return (high + 0.05) / (low + 0.05)


def luma(color):
    return 0.299 * color[0] + 0.587 * color[1] + 0.114 * color[2]


def distance(first, second):
    return sum((a - b) ** 2 for a, b in zip(first[:3], second[:3])) ** .5


def median_color(pixels):
    pixels = list(pixels)
    return tuple(round(statistics.median(pixel[channel] for pixel in pixels)) for channel in range(3))


def normalized(text):
    return "".join(char for char in text.casefold() if char.isalnum())


def similar(found, wanted):
    found, wanted = normalized(found), normalized(wanted)
    return found == wanted or (len(wanted) >= 5 and SequenceMatcher(None, found, wanted).ratio() >= .8)


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def exercise(stage, output, mode, size):
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    prefs = config / "settings.json"
    prefs.write_text(json.dumps({"theme": "daylight", "language": 0, "animation": 5, "effects": 2, "glass_gpu": False}))
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
               MAINLINE_SHELL_GPU="0", WLR_HEADLESS_OUTPUTS="1", LC_ALL="C.UTF-8", LANGUAGE="en",
               GDK_BACKEND="wayland", GTK_USE_PORTAL="0", NO_AT_BRIDGE="1",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", PATH=f"{stage / 'bin'}:{os.environ['PATH']}")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    env.pop("WAYLAND_DEBUG", None)
    physical, transform, scale_text = MODES[mode]
    scale = float(scale_text)
    width_px, height_px = (int(value) for value in physical.split("x"))
    if transform in ("90", "270"):
        width_px, height_px = height_px, width_px
    layout = (round(width_px / scale), round(height_px / scale))
    actions = []
    receipt = {"mode": mode, "physical_mode": physical, "transform": transform, "scale": scale,
               "layout_size": layout, "capture_px": [width_px, height_px], "at_spi": False,
               "pointer": "zwlr_virtual_pointer_v1 motion_absolute in layout coordinates (ui/test_session_pointer.c)",
               "binaries": {name: sha256(lib / name) for name in ("mainline-compositor", "mainline-shell")},
               "actions": actions, "themes": {}}
    capture_index = 0
    try:
        run_session(stage, output, mode, size, lib, runtime, prefs, env, physical, transform, scale_text, scale,
                    layout, actions, receipt)
    except BaseException as error:
        receipt["pass"] = False
        receipt["error"] = f"{type(error).__name__}: {error}"
        receipt["frames"] = {path.name: sha256(path) for path in sorted(output.glob("[0-9][0-9]-*.png"))}
        (output / "receipt.json").write_text(json.dumps(receipt, indent=2, ensure_ascii=False) + "\n")
        raise


def run_session(stage, output, mode, size, lib, runtime, prefs, env, physical, transform, scale_text, scale,
                layout, actions, receipt):
    capture_index = 0
    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, output / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland", compositor)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=8)

        def state():
            return json.loads(run(lib / "mainline-desktop-control", "state"))

        def window(app=SETTINGS_APP):
            return next((entry for entry in state()["windows"]
                         if entry["app"] == app and entry["rect"]["width"] > 0), None)

        run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", physical + "@60Hz", "--transform", transform,
            "--scale", scale_text, "--pos", "0,0")
        backdrop = stack.enter_context(process([sys.executable, "-B", __file__, "--fixture"], env,
                                               output / "fixture.log"))
        wait_for(lambda: (entry := window(FIXTURE_APP)) and entry["rect"]["width"] >= layout[0] - 2 and entry,
                 "maximized grey lower client", backdrop)
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        receipt["requested_window_size"] = size
        client = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "settings"],
                                             dict(env, MAINLINE_SHELL_SIZE=size), output / "settings.log"))
        receipt["window"] = wait_for(lambda: window(), "Settings toplevel", client)["rect"]

        def capture(name):
            nonlocal capture_index
            capture_index += 1
            path = output / f"{capture_index:02d}-{name}.png"
            run("grim", "-s", scale_text, "-l", "1", "-o", "HEADLESS-1", path)
            return path

        def window_box():
            rect = window()["rect"]
            return rect["x"], rect["y"], rect["width"], rect["height"]

        def ocr(path, mask, psm=None):
            x, y, w, h = window_box()
            region = tuple(round(value * scale) for value in (x, y, x + w, y + h))
            with Image.open(path) as image:
                crop = image.convert("L").crop(region)
            # Glass rims and tinted tiles confuse page segmentation. A mask
            # keeps only pixels of the theme's text polarity as black ink.
            if mask == "light":
                crop = crop.point(lambda value: 0 if value > 150 else 255)
            elif mask == "dark":
                crop = crop.point(lambda value: 0 if value < 110 else 255)
            factor = 2 if scale < 1.5 else 1
            crop = crop.resize((crop.width * factor, crop.height * factor), Image.Resampling.LANCZOS)
            source = output / "ocr-input.png"
            crop.save(source)
            # Sparse text suits the plain frame; automatic layout keeps the
            # masked tile labels apart from the rim strokes beside them.
            tsv = subprocess.check_output(["tesseract", source, "stdout", "-l", "eng",
                                           "--psm", psm or ("3" if mask else "11"), "tsv"],
                                          env=dict(env, OMP_THREAD_LIMIT="1"), stderr=subprocess.DEVNULL,
                                          text=True, timeout=20)
            words = []
            for row in csv.DictReader(io.StringIO(tsv), delimiter="\t", quoting=csv.QUOTE_NONE):
                text = (row.get("text") or "").strip()
                if row.get("level") != "5" or not text or float(row["conf"]) < 30:
                    continue
                left, top = int(row["left"]) / factor, int(row["top"]) / factor
                width, height = int(row["width"]) / factor, int(row["height"]) / factor
                # Layout coordinates of the painted word.
                words.append({"text": text, "conf": round(float(row["conf"]), 1),
                              "box": [round(region[0] / scale + left / scale, 1), round(region[1] / scale + top / scale, 1),
                                      round(width / scale, 1), round(height / scale, 1)]})
            return words

        def read(path):
            with Image.open(path) as image:
                x, y, w, h = window_box()
                body = image.convert("L").crop(tuple(round(value * scale) for value in (x, y, x + w, y + h)))
                polarity = "light" if statistics.median(body.resize((64, 64)).get_flattened_data()) < 128 else "dark"
            words = ocr(path, None) + ocr(path, polarity)
            # Automatic layout can merge a right-hand card label into its
            # neighbour; read the masked frame once more as sparse text.
            words += ocr(path, polarity, "11")
            path.with_suffix(".ocr.json").write_text(json.dumps(words, indent=1, ensure_ascii=False) + "\n")
            return words

        def find(words, text, below=None, left_of=None):
            # Prefer the exact painted word; light text on glass may lose
            # one glyph, so fall back to a close case-insensitive match.
            hits = [word for word in words if word["text"].strip(".:,") == text]
            if not hits:
                hits = [word for word in words if similar(word["text"], text)]
            if below is not None:
                hits = [word for word in hits if word["box"][1] > below]
            if left_of is not None:
                hits = [word for word in hits if word["box"][0] < left_of]
            return max(hits, key=lambda word: word["conf"]) if hits else None

        def screen(name, *required, absent=()):
            """Capture until all required words are painted; return (path, words)."""
            def ready():
                path = capture(name)
                words = read(path)
                rejected = output / f"rejected-{name}.png"
                if (all(find(words, text) for text in required) and
                        not any(find(words, text) for text in absent)):
                    rejected.unlink(missing_ok=True)
                    rejected.with_suffix(".ocr.json").unlink(missing_ok=True)
                    return path, words
                path.replace(rejected)
                path.with_suffix(".ocr.json").replace(rejected.with_suffix(".ocr.json"))
                return None
            return wait_for(ready, f"painted {required} without {absent}", client, timeout=OCR_TIMEOUT)

        def click_at(x, y, why, path):
            x, y = round(x), round(y)
            assert 0 <= x < layout[0] and 0 <= y < layout[1], (x, y, layout)
            pointer.send(f"move {x} {y} {layout[0]} {layout[1]}")
            pointer.send("press")
            pointer.send("release")
            actions.append({"click": [x, y], "target": why, "located_in": path.name})

        def park_pointer():
            """Rest the pointer on the caption: a hovered row glows and blurs OCR of its text."""
            left, top, _, _ = window_box()
            pointer.send(f"move {round(left + 120)} {round(top + 24)} {layout[0]} {layout[1]}")

        def click_word(words, path, text, **where):
            word = find(words, text, **where)
            assert word, (text, path.name)
            x, y, w, h = word["box"]
            click_at(x + w / 2, y + h / 2, f"painted word {text!r} {word['box']}", path)
            return word

        def window_pixels(path):
            x, y, w, h = window_box()
            image = Image.open(path).convert("RGB")
            return image, tuple(round(value * scale) for value in (x, y, x + w, y + h))

        def palette(path, theme):
            image, (left, top, right, bottom) = window_pixels(path)
            with image:
                body = image.crop((left + 12, top + 12, right - 12, bottom - 12))
                small = body.resize((max(1, body.width // 4), max(1, body.height // 4)), Image.Resampling.BOX)
                pixels = list(small.get_flattened_data())
                accent = rgb(PALETTES[theme]["accent"])
                # Match the artwork after Maximum glass mixes the neutral lower
                # client into the window. Some unmasked foreground stays solid.
                coverage = 190 / 255
                glass_accent = tuple(round(channel * coverage + backdrop * 255 * (1 - coverage))
                                     for channel, backdrop in zip(accent, FIXTURE_RGB))
                accent_pixels = sum(1 for pixel in body.get_flattened_data()
                                    if min(distance(pixel, accent), distance(pixel, glass_accent)) < 36)
                mean = tuple(round(statistics.fmean(pixel[c] for pixel in pixels), 1) for c in range(3))
                return {"median_rgb": median_color(pixels), "mean_rgb": mean,
                        "mean_luma": round(luma(mean), 1),
                        "accent_rgb": accent, "glass_accent_rgb": glass_accent, "accent_pixels": accent_pixels}

        def theme_matches(measure, theme):
            median = measure["median_rgb"]
            if theme == "daylight":
                return luma(median) > 170 and measure["accent_pixels"] > 150
            # Graphite #0e1013 is neutral, Aurora #080f1f is blue, AMOLED #000000 is black.
            if theme == "graphite":
                return (luma(median) < 70 and max(median) > 14 and median[2] - median[0] < 12 and
                        measure["accent_pixels"] > 150)
            if theme == "aurora":
                return luma(median) < 90 and median[2] - median[0] >= 12 and measure["accent_pixels"] > 150
            # Maximum glass gives pure black up to 33 levels of the mid-grey fixture.
            return max(median) <= 38 and max(median) - min(median) <= 6 and measure["accent_pixels"] > 150

        def text_contrast(path, words, labels):
            image, _ = window_pixels(path)
            results = {}
            with image:
                for label in labels:
                    word = find(words, label)
                    if not word:
                        results[label] = None
                        continue
                    x, y, w, h = (round(value * scale) for value in word["box"])
                    glyphs = list(image.crop((x, y, x + w, y + h)).get_flattened_data())
                    ring = [image.getpixel((column, row)) for column in range(x - 4, x + w + 4)
                            for row in (y - 4, y - 3, y + h + 2, y + h + 3)]
                    ring += [image.getpixel((column, row)) for row in range(y, y + h)
                             for column in (x - 4, x - 3, x + w + 2, x + w + 3)]
                    background = median_color(ring)
                    ranked = sorted(glyphs, key=lambda pixel: distance(pixel, background))
                    ink = median_color(ranked[-max(3, len(ranked) // 12):])
                    results[label] = {"box": word["box"], "ocr_conf": word["conf"], "ink_rgb": ink,
                                      "background_rgb": background,
                                      "wcag_ratio": round(contrast_ratio(ink, background), 2)}
            return results

        def corner_profile(path):
            image, (left, top, right, bottom) = window_pixels(path)
            grey = round(FIXTURE_RGB[0] * 255)
            corners = {}
            with image:
                inside = median_color(image.crop((left + 40, top + 60, right - 40, bottom - 40))
                                      .resize((32, 32), Image.Resampling.BOX).get_flattened_data())
                for name, (cx, cy, dx, dy) in {"top_left": (left, top, 1, 1), "top_right": (right - 1, top, -1, 1),
                                               "bottom_left": (left, bottom - 1, 1, -1),
                                               "bottom_right": (right - 1, bottom - 1, -1, -1)}.items():
                    diagonal = [image.getpixel((cx + dx * step, cy + dy * step)) for step in range(24)]
                    edge = [image.getpixel((cx + dx * step, cy + dy * 24)) for step in range(6)]
                    first_material = next((step for step, pixel in enumerate(diagonal)
                                           if distance(pixel, (grey,) * 3) > 40 and luma(pixel) > 4 or
                                           distance(pixel, inside) < 30), None)
                    corners[name] = {"diagonal_rgb": diagonal[:12], "straight_edge_rgb": edge,
                                     "corner_luma": round(luma(diagonal[0]), 1),
                                     "first_material_step": first_material}
            rounded_ok = all(corner["corner_luma"] > 40 and (corner["first_material_step"] or 0) >= 2
                             for corner in corners.values())
            return {"fixture_grey": grey, "window_inner_median": inside, "corners": corners,
                    "rounded_transparent": rounded_ok}

        def card_corners(path, words):
            """Rounded corners of each theme card.

            The card rectangle follows ui/desktop_theme.h from its painted
            label: label inset 36 lp, label band 38 lp, card 148 lp high and
            256 lp wide. A rounded transparent corner shows the page behind
            the card at the corner pixel and card material a few steps inside.
            """
            image, _ = window_pixels(path)
            status = min((word for word in words if similar(word["text"], "Current")),
                         key=lambda word: word["box"][1], default=None)
            below = status["box"][1] + 24 if status else None
            cards = {}
            with image:
                for name in THEMES:
                    word = find(words, name, below=below)
                    if not word:
                        continue
                    x, y, w, h = word["box"]
                    left = x - 36
                    bottom = y + h / 2 + 19
                    box = (left, bottom - 148, left + 256, bottom)
                    px = [round(value * scale) for value in box]
                    outside = image.getpixel((px[0] - round(6 * scale), round((px[1] + px[3]) / 2)))
                    samples = {}
                    for corner, (cx, cy, dx, dy) in {"top_left": (px[0], px[1], 1, 1),
                                                     "top_right": (px[2] - 1, px[1], -1, 1)}.items():
                        diagonal = [image.getpixel((cx + dx * step, cy + dy * step)) for step in range(14)]
                        samples[corner] = {
                            "diagonal_rgb": diagonal,
                            "corner_matches_page": distance(diagonal[0], outside) < 40,
                            "material_from_step": next((step for step, pixel in enumerate(diagonal)
                                                        if distance(pixel, outside) >= 40), None),
                            # Black square remnants are much darker than the page around the card.
                            "black_remnant": luma(outside) > 24 and any(luma(pixel) < 8 for pixel in diagonal[:4]),
                        }
                    cards[name] = {"label_box_lp": word["box"], "derived_box_lp": [round(value, 1) for value in box],
                                   "page_rgb": outside, "corners": samples}
            return cards

        # Daylight overview, then Appearance and Theme located from painted labels.
        overview_path, overview = screen("daylight-overview", *GROUPS)
        receipt["initial"] = {"frame": overview_path.name, "palette": palette(overview_path, "daylight"),
                              "corners": corner_profile(overview_path),
                              "contrast": text_contrast(overview_path, overview, GROUPS)}
        assert json.loads(prefs.read_text())["theme"] == "daylight"
        click_word(overview, overview_path, "Appearance")
        appearance_path, appearance = screen("daylight-appearance", "Theme", "Glass")
        click_word(appearance, appearance_path, "Theme")
        park_pointer()
        themes_path, themes = screen("daylight-themes", *THEMES, "Apply")
        receipt["initial"]["themes_frame"] = themes_path.name
        receipt["initial"]["themes_palette"] = palette(themes_path, "daylight")

        def read_line(path, box):
            x, y, w, h = box
            region = tuple(round(value * scale) for value in (x, y, x + w, y + h))
            with Image.open(path) as image:
                line = image.convert("L").crop(region)
            if statistics.fmean(line.get_flattened_data()) < 128:
                line = ImageOps.invert(line)
            line = line.resize((line.width * 3, line.height * 3), Image.Resampling.LANCZOS)
            source = output / "ocr-line.png"
            line.save(source)
            return subprocess.check_output(["tesseract", source, "stdout", "-l", "eng", "--psm", "7"],
                                           env=dict(env, OMP_THREAD_LIMIT="1"), stderr=subprocess.DEVNULL,
                                           text=True, timeout=20).split()

        def current_line(path, words):
            """Read the painted 'Current theme: NAME' status line as one text line.

            The line starts at the top-most painted 'Current' word ("Edit current theme"
            is a command below the cards). Cropping from there leaves the category column
            out of the line: beside the page it is a second text block, and single-line
            OCR across both dropped the theme name ("curent theme: o0'" for AMOLED)."""
            left, top, width, _ = window_box()
            for anchor in sorted((word for word in words if similar(word["text"], "Current")),
                                 key=lambda word: word["box"][1])[:1]:
                x, y, w, h = anchor["box"]
                text = read_line(path, (x - 14, y - 8, min(left + width - 24, x + 420) - x + 14, h + 16))
                if any(similar(token, "theme") for token in text):
                    return text
            # ui/desktop_theme.h paints the 40 lp status tile as the first row of
            # the page body, under the 48 lp caption and the 40 lp page header.
            return read_line(path, (left + 16, top + 108, width - 40, 48))

        def back_from_page(path, words, title):
            """Click the 40 lp Back tile that ui/desktop_settings.h paints left of the page title.

            The header row lies 60..100 lp below the window top: Back 40 lp, a 12 lp gap, the
            title's 22 lp sign in 34 lp, then the title itself."""
            top = window_box()[1]
            hits = [word for word in words if similar(word["text"], title) and top + 52 < word["box"][1] < top + 104]
            assert hits, (path.name, title)
            x, y, w, h = max(hits, key=lambda word: word["conf"])["box"]
            click_at(x - 34 - 12 - 20, y + h / 2, f"painted Back tile left of the {title!r} title", path)

        def to_overview(path, words):
            back_from_page(path, words, "Theme")
            group_path, group = screen("back-to-appearance", "Glass", "Theme")
            back_from_page(group_path, group, "Appearance")
            # The category column also lists Connections and Screen: wait for the grid itself.
            # Keyboard focus may outline the tile just left; require only the next target.
            return screen("overview", "Connections", "Screen", absent=("Theme",))

        for name in ("Graphite", "Aurora", "AMOLED", "Daylight"):
            code = THEMES[name]
            record = receipt["themes"][name] = {"code": code}
            before = json.loads(prefs.read_text())["theme"]
            click_word(themes, themes_path, name)
            staged_path, staged = screen(f"{code}-staged", name, "Apply")
            record["staged_frame"] = staged_path.name
            record["staged_saved_theme"] = json.loads(prefs.read_text())["theme"]
            assert record["staged_saved_theme"] == before, record
            click_word(staged, staged_path, "Apply", below=find(staged, name)["box"][1])
            wait_for(lambda: json.loads(prefs.read_text()).get("theme") == code, f"saved theme {code}", client)
            record["saved_theme"] = code

            def applied():
                path, words = screen(f"{code}-applied", "Current", name)
                measure = palette(path, code)
                line = current_line(path, words)
                if theme_matches(measure, code) and any(similar(text, name) for text in line):
                    return path, words, measure, line
                path.replace(output / f"rejected-{code}-palette.png")
                (output / f"rejected-{code}-palette.json").write_text(json.dumps(
                    {"palette": measure, "line": line, "matches": theme_matches(measure, code)}) + "\n")
                return None

            themes_path, themes, measure, line = wait_for(applied, f"painted {name} palette", client, timeout=OCR_TIMEOUT)
            record.update(applied_frame=themes_path.name, palette=measure, current_theme_line=line,
                          contrast=text_contrast(themes_path, themes, (*THEMES, "Current", "Apply", "Undo")),
                          window_corners=corner_profile(themes_path), card_corners=card_corners(themes_path, themes))

            # Leave for another category and come back.
            overview_path, overview = to_overview(themes_path, themes)
            overview_measure = palette(overview_path, code)
            record["overview"] = {"frame": overview_path.name, "palette": overview_measure,
                                  "matches_theme": theme_matches(overview_measure, code) or
                                  (code != "amoled" and overview_measure["median_rgb"] ==
                                   measure["median_rgb"]),
                                  "contrast": text_contrast(overview_path, overview, GROUPS),
                                  "corners": corner_profile(overview_path)}
            click_word(overview, overview_path, "Screen")
            screen_path, screen_words = screen(f"{code}-screen", "Displays")
            record["screen_frame"] = screen_path.name
            record["screen_palette"] = palette(screen_path, code)
            back_from_page(screen_path, screen_words, "Screen")
            overview_path, overview = screen(f"{code}-overview-return", "Connections", "Appearance",
                                             absent=("Displays",))
            record["overview_return_frame"] = overview_path.name
            click_word(overview, overview_path, "Appearance")
            appearance_path, appearance = screen(f"{code}-appearance-return", "Theme", "Glass")
            click_word(appearance, appearance_path, "Theme")
            park_pointer()

            def returned():
                path, words = screen(f"{code}-themes-return", "Current", name)
                measure = palette(path, code)
                line = current_line(path, words)
                return ((path, words, measure, line)
                        if theme_matches(measure, code) and any(similar(text, name) for text in line) else None)

            themes_path, themes, returned_measure, returned_line = wait_for(returned, f"{name} after Screen", client,
                                                                            timeout=OCR_TIMEOUT)
            record["after_category"] = {"frame": themes_path.name, "palette": returned_measure,
                                        "current_theme_line": returned_line,
                                        "saved_theme": json.loads(prefs.read_text())["theme"]}
            assert record["after_category"]["saved_theme"] == code
            print(json.dumps({name: {"saved": code, "median": measure["median_rgb"],
                                     "accent_pixels": measure["accent_pixels"]}}), flush=True)

        receipt["pass"] = True
        receipt["frames"] = {path.name: sha256(path) for path in sorted(output.glob("[0-9][0-9]-*.png"))}
        (output / "receipt.json").write_text(json.dumps(receipt, indent=2, ensure_ascii=False) + "\n")
        print(json.dumps({"mode": mode, "pass": True, "actions": len(actions)}), flush=True)


if __name__ == "__main__":
    if sys.argv[1:] == ["--fixture"]:
        fixture()
    else:
        start_private_test()
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("--stage", type=Path, required=True)
        parser.add_argument("--artifacts", type=Path, required=True)
        parser.add_argument("--mode", choices=MODES, default="qhd")
        parser.add_argument("--size", help="floating Settings size in lp (default depends on --mode)")
        args = parser.parse_args()
        args.artifacts.mkdir(parents=True, exist_ok=True)
        exercise(args.stage.resolve(), args.artifacts.resolve(), args.mode, args.size or SIZES[args.mode])
