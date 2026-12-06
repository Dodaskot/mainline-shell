#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify native SSD geometry transitions with Foot pixels and XDG configures."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import select
import subprocess
import tempfile
import threading
import time

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


APP = "org.mainline.QAGeometry"
TINT = (101, 194, 220)
TOP_GAP = 4  # the top panel floats this far below the output edge and counts it in its reserve (CHROME_TOP_GAP in ui/chrome.h)
FRAME_HEIGHT, PANEL, HANDLE = 38, 38, 26
TOP = PANEL + TOP_GAP
WIDTH, HEIGHT = 1280, 720
MOTION_MS = 420
SIZE_CONFIGURE = re.compile(r"\bxdg_toplevel#\d+\.configure\((\d+), (\d+),")


def box(rect):
    return rect["x"], rect["y"], rect["x"] + rect["width"], rect["y"] + rect["height"]


def pixel_bounds(image):
    # Match the terminal fill without depending on the chrome color. The small
    # tolerance avoids edge filtering and keeps wholly transparent pixels out.
    masks = [channel.point([255 if abs(value - tone) <= 7 else 0 for value in range(256)])
             for channel, tone in zip(image.split(), TINT)]
    mask = ImageChops.multiply(ImageChops.multiply(*masks[:2]), masks[2])
    bounds = mask.getbbox()
    if bounds is None:
        return None
    x1, y1, x2, y2 = bounds
    return bounds if mask.histogram()[255] > max(2000, .85 * (x2 - x1) * (y2 - y1)) else None


def intermediate_boxes(frames, start, end):
    def intermediate(rect):
        if rect is None:
            return False
        # Insist on a geometric step between the two actual client bounds. A
        # fade at an endpoint or a clipped snapshot outside the travel range
        # cannot satisfy the gate.
        inside = all(min(a, b) - 3 <= edge <= max(a, b) + 3 for edge, a, b in zip(rect, start, end))
        return inside and all(max(abs(edge - bound) for edge, bound in zip(rect, limits)) > 8
                              for limits in (start, end))

    return list(dict.fromkeys(frame["client_bounds"] for frame in frames if intermediate(frame["client_bounds"])))


def exercise(stage, artifacts, animated):
    artifacts.mkdir(parents=True, exist_ok=True)
    lib = stage / "lib/mainline-shell"
    with tempfile.TemporaryDirectory(prefix="geometry-", dir=os.environ["XDG_RUNTIME_DIR"]) as private, ExitStack() as stack:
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
                   MAINLINE_SHELL_SESSION="1", WLR_HEADLESS_OUTPUTS="1", GTK_USE_PORTAL="0", GDK_BACKEND="wayland",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", LC_ALL="C.UTF-8")
        env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                 env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                       if path.is_socket()), None), "private Wayland", compositor)
        chrome = stack.enter_context(process([lib / "native-session-start"], env, artifacts / "chrome.log"))
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"
        foot_trace = artifacts / "foot-wayland.log"

        def window():
            state = json.loads(subprocess.check_output([lib / "mainline-desktop-control", "state"], env=env, timeout=4))
            return next((row for row in state["windows"] if row["app"] == APP), None)

        def key(code):
            for command in ("m 64 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"

        def caption_maximize():
            rect = window()["rect"]
            x, y = rect["x"] + rect["width"] - 59, rect["y"] - FRAME_HEIGHT // 2
            pointer.send(f"move {x} {y} {WIDTH} {HEIGHT}")
            pointer.send("press")
            pointer.send("release")

        def open_foot():
            stack.enter_context(process([
                "foot", "-a", APP, "-T", "Wayland geometry", "-w", "520x330", "-o", "csd.preferred=server",
                "-o", "colors-dark.background=65c2dc", "-o", "main.pad=0x0", "sh", "-c",
                "printf 'Native Wayland geometry fixture\\n'; sleep 60"], dict(env, WAYLAND_DEBUG="client"), foot_trace))

        def record(name, action):
            captures, errors = [], []
            stop = threading.Event()

            def capture():
                try:
                    while not stop.is_set():
                        file = artifacts / f"{name}-{len(captures):02}.png"
                        began = time.monotonic()
                        subprocess.run(["grim", "-l", "1", file], env=env, check=True, timeout=4)
                        captures.append((began, time.monotonic(), file))
                except (OSError, subprocess.SubprocessError) as error:
                    errors.append(str(error))

            before = window()
            thread = threading.Thread(target=capture)
            thread.start()
            try:
                wait_for(lambda: len(captures) >= 3, "baseline Wayland captures", compositor)
                log_start = foot_trace.stat().st_size if foot_trace.exists() else 0
                trigger = time.monotonic()
                action()
                time.sleep(MOTION_MS / 1000 + .22)
            finally:
                stop.set()
                thread.join()
            assert not errors, errors
            after = window()
            assert after and after["rect"]["width"] and after["focused"] and not after["hidden"], after
            with foot_trace.open() as stream:
                stream.seek(log_start)
                configures = [tuple(map(int, size)) for size in SIZE_CONFIGURE.findall(stream.read())]
            rect = after["rect"]
            center = (rect["x"] + rect["width"] // 2, rect["y"] + rect["height"] // 2)
            frames = []
            for began, ended, filename in captures:
                with Image.open(filename) as source:
                    image = source.convert("RGB")
                frames.append({"request_ms": round((began - trigger) * 1000), "capture_ms": round((ended - trigger) * 1000),
                               "png": filename.name, "client_bounds": pixel_bounds(image),
                               "center_green": image.getpixel(center)[1]})
            initial, final = frames[0]["client_bounds"], frames[-1]["client_bounds"]
            assert final == box(rect), (name, final, rect)
            assert initial == (box(before["rect"]) if before else None), (name, before, initial)
            return {"before": before, "after": after, "frames": frames, "configures": configures,
                    "trigger_monotonic": trigger,
                    "intermediate_bounds": intermediate_boxes(frames, initial, final) if initial else []}

        # Start capture after the panel reservations are settled. The configure
        # and final pixel checks below independently ensure they participated.
        time.sleep(.65)
        assert chrome.poll() is None
        samples = {"map": record("map", open_foot)}
        for name, action in (("maximize", caption_maximize), ("restore", caption_maximize),
                             ("snap", lambda: key(105)), ("unsnap", lambda: key(108))):
            samples[name] = record(name, action)

        reversed_at = 0.
        def reverse_maximize():
            nonlocal reversed_at
            command = [lib / "mainline-desktop-control", "window", str(window()["id"]), "maximize"]
            subprocess.run(command, env=env, check=True, timeout=4)
            time.sleep(.15)
            reversed_at = time.monotonic()
            subprocess.run(command, env=env, check=True, timeout=4)

        reversal = record("reversal", reverse_maximize)
        reversal["reversed_ms"] = round((reversed_at - reversal.pop("trigger_monotonic")) * 1000)
        for phase in samples.values():
            phase.pop("trigger_monotonic")
        samples["reversal"] = reversal

    path = artifacts / "result.json"
    path.write_text(json.dumps({"motion_ms": MOTION_MS if animated else 0, "phases": samples}, indent=2) + "\n")
    return samples, foot_trace


def verify(samples, foot_trace, animated):
    mapped = samples["map"]
    assert re.search(r"zxdg_toplevel_decoration_v1#\d+\.configure\(2\)", foot_trace.read_text())
    idle, full = (mapped["frames"][index]["center_green"] for index in (0, -1))
    assert full - idle > 50
    mid_tones = {row["center_green"] for row in mapped["frames"] if idle + 12 < row["center_green"] < full - 12}
    assert (len(mid_tones) >= 3 if animated else not mid_tones), sorted(mid_tones)
    original = mapped["after"]
    target_y = TOP + FRAME_HEIGHT
    expanded = (0, target_y, WIDTH, HEIGHT)
    snapped = (0, target_y, WIDTH // 2, HEIGHT)
    floating = box(original["rect"])
    for name, final in (("maximize", expanded), ("restore", floating), ("snap", snapped), ("unsnap", floating)):
        phase = samples[name]
        state = phase["after"]
        assert state["id"] == original["id"] and state["output"] == original["output"]
        assert state["maximized"] == (name == "maximize") and state["snap"] == ("left" if name == "snap" else "")
        assert box(state["rect"]) == final, (name, state, final)
        old, new = phase["before"]["rect"], state["rect"]
        old_size, new_size = (old["width"], old["height"]), (new["width"], new["height"])
        sizes = [size for size in phase["configures"] if all(size)]
        assert len(phase["configures"]) <= 3, (name, phase["configures"])
        assert new_size in sizes and len(sizes) <= 2 and set(sizes) <= {old_size, new_size}, (name, sizes)
        bounds = phase["intermediate_bounds"]
        assert (len(bounds) >= 2 if animated else not bounds), (name, bounds, foot_trace.parent / "result.json")
    reversal = samples["reversal"]
    assert box(reversal["after"]["rect"]) == floating and not reversal["after"]["maximized"]
    if animated:
        time_ms = reversal["reversed_ms"]
        widths = [bounds[2]-bounds[0] for frame in reversal["frames"] if (bounds := frame["client_bounds"])
                  and time_ms+18 <= frame["request_ms"] <= time_ms+118]
        assert len(widths) >= 2 and max(widths[1:]) > widths[0]+4, (time_ms, widths)


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    runs = {mode: exercise(args.stage.resolve(), args.artifacts.resolve() / mode, animated)
            for mode, animated in (("animated", True), ("reduced", False))}
    for mode in ("reduced", "animated"):
        samples, trace = runs[mode]
        print(mode, json.dumps({name: len(phase["intermediate_bounds"]) for name, phase in samples.items()}))
        verify(samples, trace, mode == "animated")
    print("Native SSD window geometry motion passed")
