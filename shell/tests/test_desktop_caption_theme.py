#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Switch themes without moving or refocusing a real SSD window."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import subprocess
import sys

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import wait_for


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
import theme_codec


APP = "org.mainline.CaptionTheme"
FOOT_BACKGROUND = (101, 194, 220)


def different(one, two):
    return ImageChops.difference(one, two).getbbox() is not None


def exercise(artifacts, stage, source_theme):
    artifacts.mkdir(parents=True, exist_ok=True)
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    model = {"format": 1, "code": "qa-caption", "name": "Caption test", "dark": True,
             "colors": {"bg": "#131a17", "panel": "#102d20", "panel2": "#175038",
                        "text": "#f6fff8", "muted": "#bbddd0", "accent": "#88ffbb", "on_accent": "#0c2317"}}
    payload = source_theme.read_bytes() if source_theme else json.dumps(model).encode()
    code, _, _, compiled = theme_codec.compile_theme(payload)
    theme_codec.write_file(config / "themes", f"{code}.theme", compiled)
    glass = theme_codec.read_interface_colors(config / "themes" / f"{code}.theme")["panel2"]
    expected_rgb = tuple((glass >> shift) & 255 for shift in (16, 8, 0))

    def select_theme(name):
        theme_codec.write_file(config, "settings.json", json.dumps({"theme": name, "animation": "off"}).encode())

    select_theme("graphite")
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", WLR_HEADLESS_OUTPUTS="1",
               GDK_BACKEND="wayland", GTK_USE_PORTAL="0")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    control = lib / "mainline-desktop-control"
    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                             env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()),
                                                       None), "private Wayland", server)
        chrome = stack.enter_context(process([sys.executable, "-B", lib / "desktop_chrome.py"],
                                             env, artifacts / "desktop.log"))
        stack.enter_context(process(["foot", "-a", APP, "-T", "SSD theme", "-w", "520x300",
                                     "-o", "csd.preferred=server", "-o", "colors-dark.background=65c2dc",
                                     "sleep", "75"],
                                    dict(env, WAYLAND_DEBUG="client"), artifacts / "client.log"))

        def find_window():
            state = json.loads(subprocess.check_output([control, "state"], env=env, timeout=4))
            return next((row for row in state["windows"] if row["app"] == APP and row["focused"] and
                         row["rect"]["width"] >= 450 and row["rect"]["height"] >= 250), None)

        def capture(path):
            subprocess.run(["grim", path], env=env, check=True, timeout=4)
            with Image.open(path) as frame:
                return frame.convert("RGB")

        window = wait_for(find_window, "real Foot window", server)
        rect = window["rect"]
        center = rect["x"] + rect["width"] // 2
        panel = (120, 6, 166, 25)

        def settled_initial():
            frame = capture(artifacts / "01-graphite.png")
            # Locate the painted client buffer. During startup the protocol
            # rectangle and the scene's displayed position can differ.
            body = next((y for y in range(50, frame.height - 70)
                         if frame.getpixel((center, y)) == FOOT_BACKGROUND
                         and frame.getpixel((center, y + 60)) == FOOT_BACKGROUND), None)
            if body is None:
                return None
            if frame.getpixel((center, body - 20)) == frame.getpixel((center, body - 47)):
                return None
            # The native panel can use the same surface color as the desktop.
            # Its visible module label has foreground pixels within this region.
            low, high = frame.crop(panel).convert("L").getextrema()
            if high - low < 50:
                return None
            return frame, (center - 29, body - 33, center + 29, body - 13)

        initial, caption = wait_for(settled_initial, "painted panel and server titlebar", chrome)
        window = find_window()
        assert window, "Focus changed before the theme switch"
        (artifacts / "setup.json").write_text(json.dumps({"window": window, "region": caption, "expected": expected_rgb}) + "\n")

        def caption_rgb(frame):
            return frame.crop(caption).getpixel((20, 7))

        select_theme(code)
        out = artifacts / "02-custom.png"

        def themed_caption():
            frame = capture(out)
            sample = caption_rgb(frame)
            if (different(frame.crop(panel), initial.crop(panel)) and different(frame.crop(caption), initial.crop(caption))
                    and all(abs(actual - expected) <= 23 for actual, expected in zip(sample, expected_rgb))):
                return frame

        try:
            custom = wait_for(themed_caption, "imported colors on the panel and unchanged-focus titlebar", chrome)
        except RuntimeError as error:
            raise RuntimeError(f"{error} (caption RGB {caption_rgb(capture(out))}, expected {expected_rgb})") from error
        select_theme("daylight")
        out = artifacts / "03-daylight.png"

        def built_in_caption():
            frame = capture(out)
            return frame if different(frame.crop(panel), custom.crop(panel)) and min(caption_rgb(frame)) > 160 else None

        daylight = wait_for(built_in_caption, "built-in theme restored on the same caption", chrome)
        final = find_window()
        assert final and all(final[key] == window[key] for key in ("id", "pid", "rect", "output", "focused")), (window, final)
        captions = [list(caption_rgb(frame)) for frame in (initial, custom, daylight)]
        result = {"caption": caption, "graphite_custom_daylight_rgb": captions, "window_unchanged": True}
        (artifacts / "result.json").write_text(json.dumps(result, indent=2) + "\n")
        print(json.dumps(result))


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--theme-source", type=Path, help="optional local theme payload for private verification")
    args = parser.parse_args()
    exercise(args.artifacts.resolve(), args.stage.resolve(), args.theme_source)
