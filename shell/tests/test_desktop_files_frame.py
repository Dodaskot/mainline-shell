#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify the painted Files frame in a private native Wayland compositor."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import subprocess
import time

from PIL import Image, ImageChops, ImageStat

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


OUTPUT = "HEADLESS-1"
MODES = {
    "qhd": ("2560x1440", "normal", "1", (2560, 1440)),
    "portrait-90": ("1920x1080", "90", "1.25", (864, 1536)),
    "portrait-270": ("1920x1080", "270", "1.5", (720, 1280)),
    "4k": ("3840x2160", "normal", "1", (3840, 2160)),
}
COLORS = ((229, 29, 126), (9, 219, 47))
NOTE = "Reference.txt"
BUFFER_FORMAT = re.compile(r"wl_shm_pool#\d+\.create_buffer\(.*?, 0, (\d+), (\d+), \d+, (\d+)\)")


def corner_boxes(rect, extent, inset=0):
    x, y, width, height = (rect[key] for key in ("x", "y", "width", "height"))
    return [(left, top, left + extent, top + extent)
            for top in (y + inset, y + height - extent - inset)
            for left in (x + inset, x + width - extent - inset)]


def max_delta(first, second, box):
    return max(upper for _, upper in ImageChops.difference(first.crop(box), second.crop(box)).getextrema())


def exercise(stage, output, theme, mode, gpu, rapid_caption):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    (home / "Projects").mkdir(parents=True)
    (home / NOTE).write_text("The Files fixture must survive every frame transition.\n")
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(mode=0o700, parents=True)
    (config / "settings.json").write_text(json.dumps({"theme": theme, "language": 0, "animation": 5,
                                                     "effects": 2, "glass_motion": False}))
    (config / "desktop.json").write_text(json.dumps({"panel_defaults": {"height": 38, "dock_mode": "always"}}))
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if gpu else "0",
               WLR_HEADLESS_OUTPUTS="1", LC_ALL="C.UTF-8", LANGUAGE="en", GDK_BACKEND="wayland",
               GTK_USE_PORTAL="0", DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system",
               PIPEWIRE_RUNTIME_DIR=str(runtime), MAINLINE_SHELL_IIO_ROOT=str(runtime / "absent-iio"))
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=5)
    Atspi.init()
    registry = Atspi.get_desktop(0)
    physical, transform, scale, size = MODES[mode]
    width, height = size
    requested_size = "1160x776" if width > 1000 else "832x700" if width > 840 else "620x700"
    files_log = output / "files-wayland.log"
    report = {"theme": theme, "mode": physical, "transform": transform, "scale": float(scale),
              "logical_size": size, "gpu_requested": gpu, "wallpapers": COLORS, "geometry": {}}

    def set_wallpaper(color):
        pending = config / "wallpaper.next"
        Image.new("RGB", (512, 512), color).save(pending, "PNG")
        pending.chmod(0o600)
        pending.replace(config / "wallpaper.png")

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, output / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland", compositor)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=6)

        def control(*args):
            return run(lib / "mainline-desktop-control", *args)

        def window():
            return next((entry for entry in json.loads(control("state"))["windows"]
                         if entry["app"] == "org.dodaskot.MainlineShell.Files" and entry["rect"]["width"]), None)

        run("wlr-randr", "--output", OUTPUT, "--custom-mode", physical + "@60Hz", "--transform", transform,
            "--scale", scale, "--pos", "0,0")
        set_wallpaper(COLORS[0])
        desktop = stack.enter_context(process([lib / "native-session-start"], env, output / "chrome.log"))
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def capture(name):
            path = output / (name + ".png")
            run("grim", "-s", "1", "-l", "1", "-o", OUTPUT, path)
            with Image.open(path) as frame:
                assert frame.size == size, (name, frame.size, size)
                return frame.convert("RGB")

        def wait_wallpaper(name, color):
            def painted():
                frame = capture(name)
                return frame if frame.getpixel((width // 2, 150)) == color else None
            return wait_for(painted, f"painted {name}", desktop)

        wait_wallpaper("desktop-a", COLORS[0])
        files = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "files"],
                                             dict(env, MAINLINE_SHELL_SIZE=requested_size, WAYLAND_DEBUG="client"),
                                             files_log))

        def children(node):
            node.clear_cache()
            return [item for index in range(node.get_child_count()) if (item := node.get_child_at_index(index))]

        def accessible(name):
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                for app in children(registry):
                    if app.get_process_id() == files.pid:
                        return next((item for frame in children(app) for item in children(frame)
                                     if item.get_name() == name), None)
            except GLib.Error:
                return None

        def click(name):
            item = wait_for(lambda: accessible(name), name, files)
            box = item.get_extents(Atspi.CoordType.WINDOW)
            assert box.width > 0 and box.height > 0, (name, box)
            rect = window()["rect"]
            x, y = rect["x"] + box.x + box.width // 2, rect["y"] + box.y + box.height // 2
            pointer.send(f"move {x} {y} {width} {height}")
            pointer.send("press")
            pointer.send("release")
            return box

        def park_pointer():
            pointer.send(f"move 4 {height // 2} {width} {height}")

        original = wait_for(window, "Files window", files)["rect"]
        if width >= 840:
            wait_for(lambda: accessible("Storage"), "wide layout Places and storage sidebar", files)
        row = click(NOTE)
        wait_for(lambda: (item := accessible(NOTE)) and item.get_state_set().contains(Atspi.StateType.FOCUSED),
                 "file selected via its visible AT-SPI bounds", files)
        # Remove hover as an independent cause of a difference between the two wallpaper captures.
        park_pointer()
        report["geometry"]["windowed"] = original

        def configure(state, enabled, size_check):
            return wait_for(lambda: (entry := window()) and entry[state] == enabled
                            and size_check(entry["rect"]) and entry["rect"], state, files)

        def capture_states(suffix):
            frames = {"windowed": wait_wallpaper(f"windowed-{suffix}", COLORS[0 if suffix == "a" else 1])}
            click("Maximize")
            maximized = configure("maximized", True, lambda rect: rect["width"] == width)
            park_pointer()
            wait_for(lambda: accessible("Restore size"), "accessible Restore size caption", files)
            frames["maximized"] = capture(f"maximized-{suffix}")
            control("window", str(window()["id"]), "maximize")
            configure("maximized", False, lambda rect: rect == original)
            control("window", str(window()["id"]), "fullscreen")
            fullscreen = configure("fullscreen", True, lambda rect: (rect["width"], rect["height"]) == size)
            frames["fullscreen"] = capture(f"fullscreen-{suffix}")
            control("window", str(window()["id"]), "fullscreen")
            configure("fullscreen", False, lambda rect: rect == original)
            wait_for(lambda: accessible("Maximize") and accessible(NOTE), "restored caption and fixture", files)
            frames["restored"] = capture(f"restored-{suffix}")
            for state, rect in (("maximized", maximized), ("fullscreen", fullscreen), ("restored", original)):
                assert report["geometry"].setdefault(state, rect) == rect, (state, rect)
            return frames

        first = capture_states("a")
        set_wallpaper(COLORS[1])
        second = capture_states("b")
        x, y = original["x"] + row.x, original["y"] + row.y
        row_box = (x + 5, y + 5, x + row.width - 5, y + row.height - 5)
        # Compare equally settled frames after the same fullscreen/restore
        # sequence. The first windowed frame can precede GPU warm-up.
        row_difference = ImageChops.difference(first["restored"].crop(row_box), second["restored"].crop(row_box))
        report["file_row"] = {"box": row_box, "max_rgb_delta": max(hi for _, hi in row_difference.getextrema()),
                              "mean_rgb_delta": max(ImageStat.Stat(row_difference).mean)}
        if rapid_caption:
            started = time.monotonic()
            click("Maximize")
            configure("maximized", True, lambda rect: rect["width"] == width)
            click("Restore size")
            report["rapid_caption"] = {"harness_input_ms": round((time.monotonic() - started) * 1000)}
            try:
                configure("maximized", False, lambda rect: rect == original)
                report["rapid_caption"]["restored"] = True
            except RuntimeError:
                report["rapid_caption"]["restored"] = False
                capture("rapid-restore-failed")

    log = files_log.read_text()
    if rapid_caption:
        releases = re.findall(r"wl_pointer#\d+\.button\(\d+, (\d+), 272, 0\)", log)
        report["rapid_caption"]["pointer_release_interval_ms"] = (int(releases[-1]) - int(releases[-2])) & 0xffffffff
    buffers = BUFFER_FORMAT.findall(log)
    report["surface_buffers"] = [dict(width=int(w), height=int(h), format=int(fmt))
                                 for w, h, fmt in sorted(set(buffers))]
    report["gpu_active"] = "glass on the GPU:" in log and "CPU material fallback" not in log
    results = report["corners"] = {}
    for state, rect in report["geometry"].items():
        # A logical-size screencopy filters physical samples at fractional output scales.
        # Keep the square state's probes just inside the surface edge.
        inset = 2 if state == "fullscreen" else 0
        results[state] = {"wallpaper_error": [], "wallpaper_delta": [], "antialias_pixels": []}
        for box in corner_boxes(rect, 4, inset):
            if state == "maximized":
                # The desktop's own output-edge shading is visible through a rounded corner.
                assert (box[2] <= original["x"] or box[0] >= original["x"] + original["width"] or
                        box[3] <= original["y"] or box[1] >= original["y"] + original["height"]), box
            errors = []
            for frame, color in zip((first, second), COLORS):
                wallpaper = frame["windowed"].crop(box) if state == "maximized" else Image.new("RGB", (4, 4), color)
                difference = ImageChops.difference(frame[state].crop(box), wallpaper)
                errors.append(max(hi for _, hi in difference.getextrema()))
            results[state]["wallpaper_error"].append(errors)
            results[state]["wallpaper_delta"].append(max_delta(first[state], second[state], box))
        for box in corner_boxes(rect, 24):
            reds = ImageChops.subtract(first[state].crop(box), second[state].crop(box)).getchannel("R")
            results[state]["antialias_pixels"].append(sum(reds.histogram()[12:208]))

    (output / "result.json").write_text(json.dumps(report, indent=2) + "\n")
    assert buffers and all(fmt == "0" for _, _, fmt in buffers), report["surface_buffers"]
    assert not gpu or report["gpu_active"], files_log
    if theme == "daylight":
        # A visible, bounded share of the lower scene should reach the floating Daylight body.
        assert 12 <= report["file_row"]["mean_rgb_delta"] <= 34, report["file_row"]
        assert report["file_row"]["max_rgb_delta"] <= 34, report["file_row"]
    else:
        assert report["file_row"]["max_rgb_delta"] <= 1, report["file_row"]
    for state in ("windowed", "maximized", "restored"):
        assert all(max(errors) <= 1 for errors in results[state]["wallpaper_error"]), (state, results[state])
        assert min(results[state]["antialias_pixels"]) >= 3, (state, results[state])
    assert max(results["fullscreen"]["wallpaper_delta"]) <= 1, results["fullscreen"]
    assert min(min(errors) for errors in results["fullscreen"]["wallpaper_error"]) > 20, results["fullscreen"]
    if rapid_caption:
        result = report["rapid_caption"]
        assert 0 < result["pointer_release_interval_ms"] <= 400 and result["restored"], result
    print(f"PASS {theme} {mode}: rounded floating/maximized Files, opaque fullscreen, restore and AT-SPI")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--theme", choices=("daylight", "graphite", "aurora", "amoled"), required=True)
    parser.add_argument("--mode", choices=MODES, default="qhd")
    parser.add_argument("--gpu", action="store_true")
    parser.add_argument("--rapid-caption", action="store_true", help="also check a rapid Maximize then Restore click")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.theme, args.mode, args.gpu, args.rapid_caption)
