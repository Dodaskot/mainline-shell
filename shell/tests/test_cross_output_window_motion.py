#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Measure a real SSD client's path and pointer routing across two Wayland outputs."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import threading
import time

from PIL import Image

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for
from test_window_geometry_motion import PANEL, TOP, HANDLE, FRAME_HEIGHT, TINT, box, pixel_bounds


LEFT, RIGHT = "HEADLESS-2", "HEADLESS-1"
SEAM, RIGHT_WIDTH, RIGHT_HEIGHT = 1280, 720, 1280
WIDTH, CAPTURE_HEIGHT = SEAM + RIGHT_WIDTH, 900
APP = "org.mainline.QACrossOutput"
MOTION_MS = 420
MOUSE_REPORT = re.compile(rb"\x1b\[<0;(\d+);(\d+)([Mm])")


def contains(bounds, point):
    x, y = point
    return bounds[0] <= x < bounds[2] and bounds[1] <= y < bounds[3]


def output_events(trace, start, end):
    log = trace[:end].decode()
    root = re.search(r"\.get_xdg_surface\(new id xdg_surface#\d+, (wl_surface#\d+)\)", log)[1]
    fraction = re.search(rf"\.get_fractional_scale\(new id (wp_fractional_scale_v1#\d+), {root}\)", log)[1]
    names = dict(re.findall(r'(wl_output#\d+)\.name\("([^"]+)"\)', log))

    def observe(segment):
        events = re.findall(rf"\b{root}\.(enter|leave)\((wl_output#\d+)\)", segment)
        scales = re.findall(rf"\b{fraction}\.preferred_scale\((\d+)\)", segment)
        return {"surface_output": [[kind, names[output]] for kind, output in events],
                "fractional_preferred_scale": list(map(int, scales))}

    return {"initial": observe(trace[:start].decode()), "transfer": observe(trace[start:end].decode())}


def measure(stage, artifacts, animated, rotation, reverse):
    artifacts.mkdir(parents=True, exist_ok=True)
    lib = stage / "lib/mainline-shell"
    source, target = (RIGHT, LEFT) if reverse else (LEFT, RIGHT)
    target_x, target_width, target_height = (0, SEAM, 720) if reverse else (SEAM, RIGHT_WIDTH, RIGHT_HEIGHT)
    point = (SEAM - 20 if reverse else SEAM + 20, 520)
    with tempfile.TemporaryDirectory(prefix="cross-output-", dir=os.environ["XDG_RUNTIME_DIR"]) as private, ExitStack() as stack:
        runtime = Path(private)
        config = runtime / "config/mainline-shell"
        config.mkdir(parents=True, mode=0o700)
        (config / "desktop.json").write_text(json.dumps({"panel_defaults": {
            "motion_ms": MOTION_MS, "dock_mode": "gesture", "height": PANEL, "handle": HANDLE,
        }}))
        (config / "settings.json").write_text(json.dumps({"theme": "graphite", "animation": 3 if animated else 5,
                                                          "language": 0}))
        env = dict(os.environ, XDG_RUNTIME_DIR=private, XDG_CONFIG_HOME=str(config.parent),
                   MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
                   MAINLINE_SHELL_SESSION="1", WLR_HEADLESS_OUTPUTS="2", GTK_USE_PORTAL="0", GDK_BACKEND="wayland",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", LC_ALL="C.UTF-8")
        env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                 env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                       if path.is_socket()), None), "private Wayland", compositor)

        def run(*args):
            return subprocess.check_output(args, env=env, timeout=4)

        def window():
            state = json.loads(run(lib / "mainline-desktop-control", "state"))
            return next((row for row in state["windows"] if row["app"] == APP), None)

        run("wlr-randr", "--output", LEFT, "--custom-mode", "1280x720@60Hz", "--pos", "0,0",
            "--output", RIGHT, "--custom-mode", "1600x900@60Hz", "--scale", "1.25", "--transform", rotation,
            "--pos", f"{SEAM},0")
        (artifacts / "outputs.json").write_bytes(run("wlr-randr", "--json"))
        run(lib / "mainline-desktop-control", "focus-output", source)
        chrome = stack.enter_context(process([lib / "native-session-start"], env, artifacts / "chrome.log"))
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        received = runtime / "received"
        foot_trace = artifacts / "foot-wayland.log"
        foot = stack.enter_context(process([
            "foot", "-a", APP, "-T", "Cross-output Foot", "-w", "520x330", "-o", "csd.preferred=server",
            "-o", "colors-dark.background=65c2dc", "-o", "main.pad=0x0", "sh", "-c",
            r"""stty -icanon -echo min 1; printf '\033[?1000h\033[?1006h'; exec cat > "$1" """,
            "cross-output", received], dict(env, WAYLAND_DEBUG="client"), foot_trace))
        before = wait_for(window, "native Foot", foot)
        wait_for(received.exists, "running mouse-report receiver", foot)
        time.sleep(.8)
        assert chrome.poll() is None
        before = window()
        assert before["output"] == source and not contains(box(before["rect"]), point), before

        ready, stop = threading.Event(), threading.Event()
        captures, errors, hits = [], [], []

        def capture():
            try:
                while not stop.is_set():
                    path = artifacts / f"transfer-{len(captures):02}.ppm"
                    started = time.monotonic()
                    run("grim", "-g", f"0,0 {WIDTH}x{CAPTURE_HEIGHT}", "-s", "1", "-t", "ppm", path)
                    ended = time.monotonic()
                    captures.append((started, ended, path))
                    if not ready.is_set() and animated:
                        with Image.open(path) as image:
                            color = image.getpixel(point)
                        if all(abs(tone - actual) <= 7 for tone, actual in zip(TINT, color)):
                            hits.append((ended, path.with_suffix(".png").name))
                            ready.set()
            except (OSError, subprocess.SubprocessError) as error:
                errors.append(str(error))

        photographer = threading.Thread(target=capture)
        photographer.start()
        clicked = None
        try:
            wait_for(lambda: len(captures) >= 3, "initial native frames", compositor)
            trace_start = foot_trace.stat().st_size
            began = time.monotonic()
            run(lib / "mainline-desktop-control", "window", str(before["id"]), "move", target)
            if animated and ready.wait(.58):
                clicked = time.monotonic()
                pointer.send(f"move {point[0]} {point[1]} {WIDTH} {RIGHT_HEIGHT}")
                pointer.send("press")
                pointer.send("release")
            time.sleep(max(0, .88 - (time.monotonic() - began)))
        finally:
            stop.set()
            photographer.join()
        assert not errors, errors
        after = window()
        trace = foot_trace.read_bytes()
        protocol = output_events(trace, trace_start, len(trace))
        mouse = [(int(col), int(row), event.decode()) for col, row, event in MOUSE_REPORT.findall(received.read_bytes())]
        # A floating window could finish within the panel margins even if a
        # reservation was lost. Maximize separately to expose the usable area.
        run(lib / "mainline-desktop-control", "window", str(after["id"]), "maximize")
        wait_for(lambda: window()["rect"]["height"] == target_height - TOP - FRAME_HEIGHT - HANDLE,
                 "target work area after transfer", foot)
        time.sleep(MOTION_MS / 1000 + .16)
        maximized = window()
        work_area = artifacts / "target-work-area.png"
        run("grim", "-o", target, "-s", "1", "-l", "1", work_area)
        with Image.open(work_area) as image:
            work_area_pixels = pixel_bounds(image.convert("RGB"))

    frames = []
    for started, ended, path in captures:
        with Image.open(path) as screenshot:
            image = screenshot.convert("RGB")
        png = path.with_suffix(".png")
        image.save(png, compress_level=1)
        path.unlink()
        frames.append({"png": png.name, "request_ms": round((started - began) * 1000),
                       "capture_ms": round((ended - began) * 1000), "bounds": pixel_bounds(image)})
    bounds = list(dict.fromkeys(frame["bounds"] for frame in frames if frame["bounds"]))
    straddled = [rect for rect in bounds if rect[0] + 8 < SEAM < rect[2] - 8]
    result = {"before": before, "after": after, "frames": frames, "distinct_bounds": bounds,
              "seam_bounds": straddled, "point": point, "mouse": mouse, "protocol": protocol,
              "source": source, "target": target, "target_region": (target_x, target_width, target_height),
              "frame_for_click": hits[0][1] if hits else None,
              "capture_before_click_ms": round((hits[0][0] - began) * 1000) if hits else None,
              "click_ms": round((clicked - began) * 1000) if clicked else None,
              "target_maximized": maximized, "target_work_area_pixels": work_area_pixels}
    (artifacts / "result.json").write_text(json.dumps(result, indent=2) + "\n")
    return result


def verify(result, animated, expect_motion):
    before, after = result["before"], result["after"]
    source, target = result["source"], result["target"]
    target_x, target_width, target_height = result["target_region"]
    assert before["id"] == after["id"] and after["output"] == target and after["focused"] and not after["hidden"], result
    x, y, right, bottom = box(after["rect"])
    assert target_x <= x < right <= target_x + target_width, after
    assert TOP + FRAME_HEIGHT <= y < bottom <= target_height - HANDLE, after
    assert not contains(box(after["rect"]), result["point"]), after
    protocol = result["protocol"]
    preferred = {LEFT: 120, RIGHT: 150}
    assert protocol["initial"] == {"surface_output": [["enter", source]],
                                   "fractional_preferred_scale": [preferred[source]]}, protocol
    assert sorted(protocol["transfer"]["surface_output"]) == [["enter", target], ["leave", source]], protocol
    assert protocol["transfer"]["fractional_preferred_scale"] == [preferred[target]], protocol
    maximized = result["target_maximized"]
    assert maximized["id"] == after["id"] and maximized["output"] == target and maximized["maximized"]
    x, y, right, bottom = box(maximized["rect"])
    expected_area = (0, TOP + FRAME_HEIGHT, target_width, target_height - HANDLE)
    assert (x - target_x, y, right - target_x, bottom) == expected_area, maximized
    rendered_area = result["target_work_area_pixels"]
    assert rendered_area and all(abs(a - b) <= 2 for a, b in zip(rendered_area, expected_area)), rendered_area
    initial, final = result["frames"][0]["bounds"], result["frames"][-1]["bounds"]
    for actual, expected in ((initial, box(before["rect"])), (final, box(after["rect"]))):
        assert actual and all(abs(a - b) <= 2 for a, b in zip(actual, expected)), (actual, expected)
    if animated and expect_motion:
        assert len(result["seam_bounds"]) >= 2, result["distinct_bounds"]
        assert result["capture_before_click_ms"] is not None and 0 < result["click_ms"] < MOTION_MS, result
        mouse = result["mouse"]
        assert [event[2] for event in mouse] == ["M", "m"] and mouse[0][:2] == mouse[1][:2], mouse
    else:
        assert not result["seam_bounds"] and not result["mouse"], result
        assert all(rect[2] <= SEAM or rect[0] >= SEAM for rect in result["distinct_bounds"]), result


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--baseline", action="store_true", help="require the original immediate transfer")
    parser.add_argument("--rotation", choices=("90", "270"), default="90", help="rotation of the portrait output")
    parser.add_argument("--reverse", action="store_true", help="transfer from the portrait output to the landscape output")
    args = parser.parse_args()
    for mode, animated in (("reduced", False), ("animated", True)):
        report = measure(args.stage.resolve(), args.artifacts.resolve() / mode, animated, args.rotation, args.reverse)
        print(mode, json.dumps({key: report[key] for key in ("distinct_bounds", "seam_bounds", "click_ms", "mouse")}))
        verify(report, animated, not args.baseline)
    print("Cross-output window motion fixture passed")
