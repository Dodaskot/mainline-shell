#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Export the shared renderer's public wallpaper and terminal palette for GTK."""

import argparse
import json
from pathlib import Path
import re
import struct
import zlib


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def export_wallpapers(source, destination):
    text = (source / "theme_assets.h").read_text()
    width, height = (int(re.search(fr"#define BACKDROP_{unit} (\d+)", text)[1]) for unit in ("W", "H"))
    for name in ("daylight", "aurora"):
        pixels = re.search(fr"backdrop_{name}\[.*?\]=\{{(.*?)\}};", text, re.S)[1]
        pixels = bytes(map(int, re.findall(r"\d+", pixels)))
        assert len(pixels) == width * height * 3
        stride = width * 3
        data = b"".join(b"\x00" + pixels[i:i + stride] for i in range(0, len(pixels), stride))
        png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
        png += chunk(b"IDAT", zlib.compress(data)) + chunk(b"IEND", b"")
        (destination / f"wallpaper-{name}.png").write_bytes(png)


def export_terminal(source, destination):
    text = (source / "theme.h").read_text()
    themes, schemes = text.split("static const TerminalScheme terminal_schemes", 1)
    light = re.search(r"terminal_light_palette\[16\]=\{(.*?)\}", themes, re.S)[1]
    result = {"theme": {}, "scheme": {}}

    def colours(values):
        return ["#" + color.lower() for color in re.findall(r"0x([0-9a-fA-F]{6})u", values)]

    for chunk_text in re.split(r"\{\.code=", themes)[1:]:
        name = chunk_text.split('"')[1]
        values = re.search(r"\.terminal_bg=(0x[\da-f]+u),\s*\.terminal_fg=(0x[\da-f]+u),"
                           r"\s*\.terminal_palette=(\w+)", chunk_text)
        if values:
            background, foreground = colours(values[1] + "," + values[2])
            result["theme"][name] = dict(bg=background, fg=foreground,
                                         ansi=colours(light) if values[3] == "terminal_light_palette" else [])
    for chunk_text in re.split(r"\{\.code=", schemes)[1:]:
        name = chunk_text.split('"')[1]
        values = re.search(r"\.bg=(0x[\da-f]+u),\s*\.fg=(0x[\da-f]+u),\s*\.palette=\{(.*?)\}", chunk_text, re.S)
        if values:
            background, foreground = colours(values[1] + "," + values[2])
            result["scheme"][name] = dict(bg=background, fg=foreground, ansi=colours(values[3]))
    assert len(result["theme"]) == 4 and len(result["scheme"]) >= 9
    (destination / "desktop-terminal-colours.json").write_text(json.dumps(result, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--terminal-only", action="store_true")
    args = parser.parse_args()
    if not args.terminal_only:
        export_wallpapers(args.source, args.destination)
    export_terminal(args.source, args.destination)
