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


def clear_pane(sample):
    # Files' Name column, in the gap between the fixture's short filenames
    # and Modified. The 800×540 window and its scroll position stay fixed.
    return sample.crop((312, 146, 470, 396))


def presented_frame(profile, gpu=False):
    submissions = r"shell-profile submit frame=(\d+) "
    if gpu:
        submissions += r".*helper_us=[1-9]\d*"
    submitted = set(re.findall(submissions, profile))
    for frame in reversed(re.findall(r"shell-profile presented frame=(\d+) ", profile)):
        if frame in submitted:
            return int(frame)
    return None


def light_profile(profile, window_frame):
    if window_frame is None:
        return None
    line = re.search(rf"shell-profile glass frame={window_frame} .*light_stamp=(\d+) light=(\S+)", profile)
    if not line:
        return None
    submit = re.search(rf"shell-profile submit frame={window_frame} .*light_only=([01])", profile)
    return {"frame": window_frame, "stamp": int(line[1]), "uniforms": line[2].split(","),
            "light_only": bool(int(submit[1]))}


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
            wait_for(lambda: presented_frame(log.read_text(), gpu=True), "a presented Files frame drawn by GLES",
                     client, timeout=30)
        wait_for(lambda: "[recovery-ui:files-list] exit=0" in log.read_text(),
                 "the fixture directory has loaded", client)
        wait_for(lambda: presented_frame(log.read_text().rsplit("[recovery-ui:files-list]", 1)[-1], gpu),
                 "the loaded directory was presented", client, timeout=30)
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def pointer_move(x, y):
            pointer.send(f'move {x} {y} {screen["width"]} {screen["height"]}')

        def pointer_away():
            pointer_move(screen["width"] - 4, screen["height"] - 4)

        def rest_after(offset):
            suffix = log.read_text()[offset:]
            rests = list(re.finditer(r"window-light rest_ms=\d+", suffix))
            return presented_frame(suffix[rests[-1].end():], gpu) if rests else None

        def settle(offset):
            if mode == "animated":
                wait_for(lambda: rest_after(offset), "the settled light was presented", client)
            else:
                # With feedback disabled, only the pointer exit can redraw.
                time.sleep(.25)

        pointer_away()
        screenshot(env, output / "before.png")
        initial = log.read_text()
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

        def drag(origin, direction):
            x, y = origin["x"] + origin["width"] // 3, origin["y"] + 22
            pointer_move(x, y)
            time.sleep(.10)
            started = time.monotonic_ns() // 1_000_000
            pointer.send("press")
            time.sleep(.14)
            for dx in (*range(10, 111, 10), *range(100, -61, -10), *range(-50, 81, 10)):
                pointer_move(x + direction * dx, y + direction * (dx // 4))
                time.sleep(.044)
            pointer.send("release")
            return started, time.monotonic_ns() // 1_000_000

        thread = threading.Thread(target=record)
        thread.start()
        try:
            started, released = drag(before, 1)
            after = window_rect()
            assert (after["x"] - before["x"], after["y"] - before["y"]) == (80, 20), (before, after)
            pointer_away()
            settle(len(initial))
            screenshot(env, output / "settled.png")
            time.sleep(.30)
        finally:
            stop.set()
            thread.join(10)
        assert not thread.is_alive() and not errors, errors
        translated = log.read_text()
        drag(after, -1)
        assert window_rect() == before, "the return drag did not restore the original geometry"
        pointer_away()
        settle(len(translated))
        screenshot(env, output / "returned.png")
        returned = log.read_text()

    observed_before, baseline = surface_sample(output / "before.png")
    observed_after, settled = surface_sample(output / "settled.png")
    observed_return, restored = surface_sample(output / "returned.png")
    assert (observed_before, observed_after, observed_return) == (before, after, before), (
        observed_before, observed_after, observed_return, before, after)
    for label, pixels in (("translated", settled), ("returned", restored)):
        assert changed_pixels(clear_pane(baseline), clear_pane(pixels)) == 0, (label, "clear pane pixels changed")
        assert changed_pixels(baseline, pixels) == 0, (label, "surface-local pixels changed")
    lighting = {name: light_profile(profile, presented_frame(profile, gpu=True))
                for name, profile in (("before", initial), ("translated", translated), ("returned", returned))}
    if gpu:
        assert all(lighting.values()), ("missing presented GLES light profile", lighting)
        assert "GPU helper failed" not in returned, "the GPU helper fell back to CPU rendering"
        for label in ("translated", "returned"):
            assert lighting[label]["uniforms"] == lighting["before"]["uniforms"], lighting
        if mode == "animated":
            assert lighting["before"]["stamp"] < lighting["translated"]["stamp"] < lighting["returned"]["stamp"], lighting
    rows = []
    for stamp, path in frames:
        rect, pixels = surface_sample(path)
        assert pixels.size == baseline.size, (path, rect)
        rows.append({"time_ms": stamp, "path": path.name, "rect": rect,
                     "changed_pixels": changed_pixels(baseline, pixels),
                     "pane_changed_pixels": changed_pixels(clear_pane(baseline), clear_pane(pixels))})
    (output / "frames.json").write_text(json.dumps(rows))
    samples = re.findall(r"window-light sample_ms=(\d+).*settle_ms=(\d+)", translated)
    stops = re.findall(r"window-light rest_ms=(\d+)", translated)
    submissions = translated.split(f"window-light rest_ms={stops[-1]}", 1)[-1] if stops else ""
    peak = max(rows, key=lambda row: row["changed_pixels"])
    moving = [row for row in rows if started <= row["time_ms"] < released and row["rect"] != before]
    maximum = peak["changed_pixels"]
    idle_frames = len(re.findall(r"shell-profile submit frame=", submissions))
    light_only = len(re.findall(r"shell-profile submit.*light_only=1", translated))
    if mode == "animated":
        assert len(samples) >= 10 and stops and any(row["pane_changed_pixels"] > 1000 for row in moving)
        settle_elapsed = int(stops[-1]) - int(samples[-1][0])
        assert int(samples[-1][1]) <= settle_elapsed <= int(samples[-1][1]) + 160, settle_elapsed
        assert idle_frames <= 2 and (not gpu or light_only), (idle_frames, light_only)
        shutil.copy2(output / peak["path"], output / "peak.png")
    else:
        assert "window-light sample_ms=" not in returned and "window-light rest_ms=" not in returned
        assert maximum == 0 and not light_only, (maximum, light_only)
        settle_elapsed = None
    result = {"mode": mode, "gpu_requested": gpu, "start_rect": before, "end_rect": after, "frames": len(frames),
              "frames_with_moved_window_during_drag": len(moving),
              "feedback_samples": len(samples), "light_only_frames": light_only,
              "rest_elapsed_ms": settle_elapsed, "frames_after_rest_including_final": idle_frames,
              "max_changed_surface_pixels": maximum, "peak_frame": peak["path"],
              "peak_ms_from_release": peak["time_ms"] - released, "settled_pixels_equal": True,
              "return_rect": observed_return, "returned_pixels_equal": True, "light": lighting,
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
