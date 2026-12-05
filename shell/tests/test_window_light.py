#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drag the real Files window on a private native Wayland compositor and observe its glass."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import threading
import time

from PIL import Image, ImageChops

from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


def screenshot(env, path):
    subprocess.run(["grim", "-l", "1", path], env=env, check=True, timeout=4)


def surface_sample(path):
    with Image.open(path) as source:
        image = source.convert("RGB")
        # This native seat has one visible window and a solid output
        # background. Locate the window in the captured frame itself.
        background = Image.new("RGB", image.size, image.getpixel((0, 0)))
        x, y, right, bottom = ImageChops.difference(background, image).getbbox()
        rect = {"x": x, "y": y, "width": right - x, "height": bottom - y}
        # Skip caption, outer border and letterboxing for the pane comparison.
        return rect, image.crop((x + 80, y + 100, right - 80, bottom - 60))


def changed_pixels(first, second):
    red, green, blue = ImageChops.difference(first, second).split()
    return sum(ImageChops.lighter(ImageChops.lighter(red, green), blue).histogram()[1:])


def presented_gpu_frame(log):
    profile = log.read_text()
    submitted = set(re.findall(r"shell-profile submit frame=(\d+) .*helper_us=[1-9]\d*", profile))
    presented = set(re.findall(r"shell-profile presented frame=(\d+) ", profile))
    return bool(submitted & presented)


def exercise(stage, output, mode, gpu):
    output.mkdir()
    lib = stage / "lib/mainline-shell"
    with tempfile.TemporaryDirectory(prefix="mainline-window-light-") as directory, ExitStack() as stack:
        runtime = Path(directory)
        settings = runtime / "config/mainline-shell"
        home = runtime / "home"
        settings.mkdir(parents=True)
        home.mkdir()
        for index in range(10):
            (home / f"Sample {index:02}.txt").write_text("Private Wayland glass test\n")
        (settings / "settings.json").write_text(json.dumps({
            "animation": 5 if mode == "reduced" else 3,
            "effects": 2, "theme": "aurora", "glass_style": 0, "glass_gpu": True,
            "glass_motion": False,
        }))
        (settings / "desktop.json").write_text(json.dumps({"panel_defaults": {"motion_ms": 180}}))
        env = dict(os.environ, HOME=str(home), XDG_RUNTIME_DIR=str(runtime),
                   XDG_CONFIG_HOME=str(settings.parent), XDG_CACHE_HOME=str(runtime / "cache"),
                   XDG_DATA_HOME=str(runtime / "data"), XDG_DATA_DIRS=str(stage / "share"),
                   DBUS_SESSION_BUS_ADDRESS=f"unix:path={runtime}/absent",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system",
                   MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_PROFILE="1",
                   MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_SIZE="800x540",
                   MAINLINE_SHELL_IIO_ROOT=str(runtime / "absent-iio"),
                   MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if gpu else "0",
                   MESA_SHADER_CACHE_DIR=str(output.parent / "mesa-cache"),
                   LIBGL_ALWAYS_SOFTWARE=os.environ.get("LIBGL_ALWAYS_SOFTWARE", "1"),
                   EGL_PLATFORM="surfaceless", GIO_USE_VFS="local", WLR_HEADLESS_OUTPUTS="1",
                   LC_ALL="C.UTF-8", LANGUAGE="en", GTK_USE_PORTAL="0")
        for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK", "I3SOCK",
                    "MAINLINE_SHELL_SESSION_PROFILE", "MAINLINE_SHELL_GRAVITY_HELPER", "DBUS_STARTER_ADDRESS"):
            env.pop(key, None)
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, output / "compositor.log"))
        display = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*") if path.is_socket()), None),
                           "native Wayland socket", compositor)
        env["WAYLAND_DISPLAY"] = display

        def state():
            return json.loads(subprocess.check_output([lib / "mainline-desktop-control", "state"],
                                                      env=env, timeout=3))

        renderer = lib / "mainline-shell"
        command = [stage / "bin/mainline-shell", "--desktop-page", "files"]
        if mode == "foreign":
            # Same executable bytes and application ID, different inode from
            # the designated session renderer.
            copy = Path(shutil.copy2(renderer, home / "other-renderer"))
            command = [copy, "--wayland", "--shell-helper", lib / "desktop.py", "--desktop-page", "files"]
        log = output / "renderer.log"
        client = stack.enter_context(process(command, env, log))

        def window_rect():
            return next((window["rect"] for window in state()["windows"]
                         if window["app"] == "org.dodaskot.MainlineShell.Files" and window["rect"]["width"]), None)

        before = wait_for(window_rect, "renderer's XDG toplevel", client)
        screen = state()["outputs"][0]["rect"]
        info = subprocess.check_output(["wayland-info"], env=env, text=True, timeout=3)
        assert "mainline_window_light_manager_v1" not in info, "unrelated Wayland clients see private feedback"
        assert before["width"] + 250 < screen["width"] and before["height"] + 80 < screen["height"]
        if gpu:
            # The GPU helper starts after the first CPU frame. Cold shader
            # compilation on software GLES can extend beyond the whole drag.
            wait_for(lambda: presented_gpu_frame(log), "a presented Files frame drawn by GLES",
                     client, timeout=30)
        else:
            time.sleep(1)
        screenshot(env, output / "before.png")
        frames, errors = [], []
        stop = threading.Event()

        def record():
            try:
                while not stop.is_set():
                    stamp = time.monotonic_ns() // 1_000_000
                    path = output / f"frame-{len(frames):04}.png"
                    screenshot(env, path)
                    frames.append((stamp, path))
            except (OSError, subprocess.SubprocessError) as error:
                errors.append(str(error))

        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        x, y = before["x"] + before["width"] // 3, before["y"] + 22

        def move(dx, dy):
            pointer.send(f'move {x + dx} {y + dy} {screen["width"]} {screen["height"]}')

        move(0, 0)
        thread = threading.Thread(target=record)
        thread.start()
        try:
            time.sleep(.10)
            started = time.monotonic_ns() // 1_000_000
            pointer.send("press")
            time.sleep(.14)
            for dx in (*range(10, 111, 10), *range(100, -61, -10), *range(-50, 81, 10)):
                move(dx, dx // 4)
                time.sleep(.044)
            pointer.send("release")
            released = time.monotonic_ns() // 1_000_000
            after = window_rect()
            assert (after["x"] - before["x"], after["y"] - before["y"]) == (80, 20), (before, after)
            time.sleep(.50)
            screenshot(env, output / "settled.png")
            time.sleep(.30)
        finally:
            stop.set()
            thread.join(10)
        assert not thread.is_alive() and not errors, errors

    observed_before, baseline = surface_sample(output / "before.png")
    observed_after, settled = surface_sample(output / "settled.png")
    assert (observed_before, observed_after) == (before, after), (observed_before, observed_after, before, after)
    assert changed_pixels(baseline, settled) == 0, "the glass did not return to the same surface-local pixels"
    rows = []
    for stamp, path in frames:
        rect, pixels = surface_sample(path)
        assert pixels.size == baseline.size, (path, rect)
        rows.append({"time_ms": stamp, "path": path.name, "rect": rect,
                     "changed_pixels": changed_pixels(baseline, pixels)})
    (output / "frames.json").write_text(json.dumps(rows))
    samples = re.findall(r"window-light sample_ms=(\d+).*settle_ms=(\d+)", log.read_text())
    stops = re.findall(r"window-light rest_ms=(\d+)", log.read_text())
    submissions = log.read_text().split(f"window-light rest_ms={stops[-1]}", 1)[-1] if stops else ""
    peak = max(rows, key=lambda row: row["changed_pixels"])
    moving = [row for row in rows if started <= row["time_ms"] < released and row["rect"] != before]
    maximum = peak["changed_pixels"]
    idle_frames = len(re.findall(r"shell-profile submit frame=", submissions))
    light_only = len(re.findall(r"shell-profile submit.*light_only=1", log.read_text()))
    if mode == "animated":
        assert len(samples) >= 10 and stops and any(row["changed_pixels"] > 1000 for row in moving)
        settle_elapsed = int(stops[-1]) - int(samples[-1][0])
        assert int(samples[-1][1]) <= settle_elapsed <= int(samples[-1][1]) + 160, settle_elapsed
        assert idle_frames <= 2 and (not gpu or light_only), (idle_frames, light_only)
        shutil.copy2(output / peak["path"], output / "peak.png")
    else:
        assert not samples and not stops and maximum == 0 and not light_only, (samples, stops, maximum, light_only)
        settle_elapsed = None
    result = {"mode": mode, "gpu_requested": gpu, "start_rect": before, "end_rect": after, "frames": len(frames),
              "frames_with_moved_window_during_drag": len(moving),
              "feedback_samples": len(samples), "light_only_frames": light_only,
              "rest_elapsed_ms": settle_elapsed, "frames_after_rest_including_final": idle_frames,
              "max_changed_surface_pixels": maximum, "peak_frame": peak["path"],
              "peak_ms_from_release": peak["time_ms"] - released, "settled_pixels_equal": True,
              "unrelated_registry_hides_feedback": True}
    (output / "receipt.json").write_text(json.dumps(result, indent=2) + "\n")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True, help="staged prefix, e.g. /tmp/stage/usr")
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--gpu", action="store_true", help="require the GLES helper's light-only submissions")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    results = [exercise(args.stage.resolve(), args.artifacts / mode, mode, args.gpu)
               for mode in ("animated", "reduced", "foreign")]
    print(json.dumps(results, indent=2))
