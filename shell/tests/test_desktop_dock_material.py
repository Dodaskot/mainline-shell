#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Measure the desktop dock over a repainting, ordinary Wayland window."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import signal
import subprocess
import sys

from PIL import Image, ImageStat
from private_bus import start_private_test
from test_desktop_glass_backdrop import COLORS, PATTERN_APP, contrast, fixture
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


def colour_delta(first, second, area):
    a = ImageStat.Stat(first.crop(area)).mean
    b = ImageStat.Stat(second.crop(area)).mean
    return max(abs(left - right) for left, right in zip(a, b))


def dock_spans_probe(shot, background, centre, y):
    # The collapsed handle and its tooltip can both change the central blur probe.
    # The expanded dock on this output also covers stripes beyond both of them.
    for left in (centre - 170, centre + 146):
        if colour_delta(shot, background, (left, y, left + 24, y + 1)) <= 8:
            return False
    return True


def exercise(stage, out, theme, renderer, expected_blur, gesture):
    out.mkdir(parents=True, exist_ok=True)
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True)
    (config / "settings.json").write_text(json.dumps({"theme": theme, "effects": 2, "language": 0}))
    panel = {"dock_mode": "gesture" if gesture else "always", "motion_ms": 0}
    (config / "desktop.json").write_text(json.dumps({"panel_defaults": panel}))
    lib = stage / "lib/mainline-shell"
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", WLR_HEADLESS_OUTPUTS="1", WLR_RENDERER=renderer,
               MAINLINE_SCENE_GLASS="1", GDK_BACKEND="wayland", GTK_USE_PORTAL="0")

    def run(*cmd):
        return subprocess.check_output(cmd, env=env, timeout=6)

    def capture(name):
        path = out / (name + ".png")
        run("grim", "-s", "1", "-o", "HEADLESS-1", path)
        with Image.open(path) as image:
            return image.convert("RGB")

    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"], env, out / "server.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((s.name for s in runtime.glob("wayland-*") if s.is_socket()), None),
                                          "private output", server)
        run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", "1280x720@60Hz")
        app = stack.enter_context(process([sys.executable, __file__, "--pattern"], env, out / "app.log"))

        def pattern_window():
            return next((w for w in json.loads(run(lib / "mainline-desktop-control", "state"))["windows"]
                         if w["app"] == PATTERN_APP and w["rect"]["height"] > 0), None)

        window = wait_for(pattern_window, "floating striped client", app)
        # Sample exposed glass below the tile labels. Both layer roles float ten lp above the desktop edge.
        x, y, span = 1280 // 2 - 64, 720 - 16, 128
        area = (x, y, x + span, y + 1)

        assert not window["maximized"], window

        palette = sorted(tuple(round(v * 255) for v in colour) for colour in COLORS[0])

        def striped():
            shot = capture("window")
            # An animating client can already have visible stripes before its first full-opacity frame.
            pair = sorted(shot.getpixel((column, y)) for column in (x, x + 8))
            if all(abs(a - b) <= 2 for pixel, colour in zip(pair, palette) for a, b in zip(pixel, colour)):
                return shot

        raw = wait_for(striped, "striped floating window painted beneath dock position", app)
        chrome = stack.enter_context(process([sys.executable, "-B", lib / "desktop_chrome.py"], env, out / "chrome.log"))

        if gesture:
            point = (640, 708)
            def collapsed_handle():
                shot = capture("handle")
                outside_grip = (point[0] - 52, point[1] - 17)
                return shot.getpixel(point) != raw.getpixel(point) and shot.getpixel(outside_grip) == raw.getpixel(outside_grip)

            wait_for(collapsed_handle, "collapsed gesture handle before opening the dock", chrome)
            pointer = VirtualPointer(runtime, env)
            stack.callback(pointer.close)
            pointer.send("move 640 708 1280 720")
            pointer.send("press")
            pointer.send("release")

        def painted():
            shot = capture("dock-a")
            if colour_delta(shot, raw, area) > 8 and dock_spans_probe(shot, raw, x + span // 2, y):
                return shot

        first = wait_for(painted, "expanded dock across the stripe field", chrome)
        app.send_signal(signal.SIGUSR1)

        def repainted():
            shot = capture("dock-b")
            # Wait for the new palette in both the uncovered window and the overlying dock.
            if shot.getpixel((x, y - 100)) != raw.getpixel((x, y - 100)) and colour_delta(first, shot, area) > 8:
                return shot

        second = wait_for(repainted, "lower window and dock repaint", app)
        delta = colour_delta(first, second, area)
        raw_edges, filtered_edges = contrast(raw, x, y, span), contrast(first, x, y, span)
        used_glass = "Live scene glass via GLES2" in (out / "server.log").read_text()
        result = {"theme": theme, "renderer": renderer, "dock_mode": panel["dock_mode"], "scene_glass": used_glass,
                  "probe": list(area), "uncovered_edge_contrast": raw_edges, "dock_edge_contrast": filtered_edges,
                  "lower_window_colour_delta": delta, "floating_window": window["rect"]}
        (out / "result.json").write_text(json.dumps(result, indent=2)+"\n")
        if expected_blur is not None:
            assert used_glass == expected_blur, result
            # The dock is frosted and dense so it reads in front of windows
            # that pass under it, yet its live backdrop still follows them.
            assert delta >= 12, result
            if expected_blur:
                assert filtered_edges < raw_edges * .45, result
        print(json.dumps(result))


if __name__ == "__main__":
    if sys.argv[1:] == ["--pattern"]:
        fixture(maximize=False)
    else:
        start_private_test()
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("stage", type=Path)
        parser.add_argument("out", type=Path)
        parser.add_argument("theme", choices=("daylight", "graphite", "aurora", "amoled"))
        parser.add_argument("renderer", choices=("gles2", "pixman"))
        parser.add_argument("--gesture", action="store_true", help="Reveal the dock by clicking the gesture handle")
        parser.add_argument("--baseline", action="store_true", help="Record a previous package for comparison")
        args = parser.parse_args()
        exercise(args.stage.resolve(), args.out.resolve(), args.theme, args.renderer,
                 None if args.baseline else args.renderer == "gles2", args.gesture)
