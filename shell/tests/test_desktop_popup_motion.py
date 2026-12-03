#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Measure desktop popup frames and input delivery on private native Wayland."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import select
import subprocess
import time

from PIL import Image, ImageChops, ImageStat

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


MOTION_MS = 420


def pixel_difference(image, reference):
    return sum(ImageStat.Stat(ImageChops.difference(image, reference)).mean)


def intermediate(frames):
    return [frame for frame in frames if .08 < frame["opacity"] < .92]


def exercise(stage, artifacts):
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = runtime / "config/mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    (config / "desktop.json").write_text(json.dumps({"panel_defaults": {"motion_ms": MOTION_MS}}))
    settings = config / "settings.json"
    palette = {"theme": "graphite", "language": 0, "animation": 3}
    settings.write_text(json.dumps(palette))
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_GPU="0",
               MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_SESSION="1",
               GDK_BACKEND="wayland",
               WLR_HEADLESS_OUTPUTS="2", GTK_USE_PORTAL="0", LC_ALL="C.UTF-8", LANGUAGE="en",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", PIPEWIRE_RUNTIME_DIR=str(runtime))
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    artifacts.mkdir(parents=True, exist_ok=True)
    observations = {"duration_ms": MOTION_MS}
    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                 env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                       if path.is_socket()), None), "Wayland socket", compositor)
        chrome = stack.enter_context(process([lib / "native-session-start"], env, artifacts / "chrome.log"))
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"

        def control(*request):
            return subprocess.check_output([lib / "mainline-desktop-control", *request], env=env, timeout=4)

        def state():
            return json.loads(control("state"))

        left, right = sorted(state()["outputs"], key=lambda output: output["rect"]["x"])
        bounds = [output["rect"] for output in (left, right)]
        width = max(rect["x"] + rect["width"] for rect in bounds)
        height = max(rect["y"] + rect["height"] for rect in bounds)
        left_x, left_y = (left["rect"][key] for key in ("x", "y"))
        right_x, right_y = (right["rect"][key] for key in ("x", "y"))
        panel_crop = f"{left_x + 900},{left_y + 47} 364x442"
        adjacent_crop = f"{right_x + 900},{right_y + 47} 364x442"
        received = runtime / "received"
        target = stack.enter_context(process([
            "foot", "-a", "qa.popup-control", "sh", "-c",
            r"""stty -icanon -echo min 1; printf '\033[?1000h\033[?1006h'; exec cat > "$1" """,
            "popup-test", received], env, artifacts / "foot.log"))

        def app_window():
            return next((entry for entry in state()["windows"] if entry["app"] == "qa.popup-control"), None)

        client = wait_for(app_window, "adjacent Foot window", target)
        control("window", str(client["id"]), "move", right["name"])
        client = wait_for(lambda: app_window() if app_window()["output"] == right["name"] else None,
                          "window on adjacent output", target)
        wait_for(received.exists, "running command in Wayland client", target)
        rect = client["rect"]

        def click(x, y):
            pointer.send(f"move {x} {y} {width} {height}")
            pointer.send("press")
            pointer.send("release")

        def toggle():
            click(left_x + 1249, left_y + 20)

        def key(code, mods=0):
            for command in (f"m {mods} 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"

        def capture(name, *, region=panel_crop):
            path = artifacts / (name + ".png")
            args = ["-g", region] if region else []
            subprocess.run(["grim", "-l", "1", *args, path], env=env, check=True, timeout=4)
            with Image.open(path) as image:
                return image.convert("RGB")

        def record(label, transition, *, seconds=.63, region=panel_crop):
            began = time.monotonic()
            transition()
            frames = []
            while time.monotonic() - began < seconds:
                name = f"{label}-{len(frames):02}"
                image = capture(name, region=region)
                frames.append((round((time.monotonic() - began) * 1000), name + ".png", image))
                time.sleep(.017)
            return frames

        time.sleep(.8)
        assert chrome.poll() is None
        idle = capture("closed")
        adjacent = capture("adjacent-closed", region=adjacent_crop)
        opening = record("opening", toggle)
        shown = capture("opened")
        contrast = pixel_difference(shown, idle)

        def levels(frames, rest=idle, peak=contrast):
            return [{"at_ms": ms, "image": name, "opacity": round(pixel_difference(image, rest) / peak, 4)}
                    for ms, name, image in frames]

        assert contrast > 5, f"Quick settings panel has insufficient pixel contrast: {contrast}"
        assert pixel_difference(capture("adjacent-opened", region=adjacent_crop), adjacent) < 1
        capture("desktop-opened", region=None)
        observations["opening"] = levels(opening)
        observations["escape"] = levels(record("escape", lambda: key(1)))
        toggle()
        time.sleep(.55)

        def outside():
            click(rect["x"] + rect["width"] // 2, rect["y"] + rect["height"] // 2)
            key(30)  # a sent to Foot while the overlay is still visibly closing.
            wait_for(lambda: received.read_bytes().endswith(b"a"), "input under fading popup", target)

        observations["outside"] = levels(record("outside", outside))
        observations["adjacent_received"] = received.read_text()
        capture("desktop-after-outside", region=None)
        toggle()
        time.sleep(.55)
        observations["reversing_close"] = levels(record("reversing-close", lambda: key(1), seconds=.22))
        observations["reopen"] = levels(record("reopen", toggle))
        key(1)
        time.sleep(.55)

        # Super+Tab opens a real overview on the focused Foot output.
        control("window", str(client["id"]), "focus")
        overview_area = f"{right_x + 160},{right_y + 408} 960x260"
        overview_idle = capture("overview-closed", region=overview_area)
        key(15, 64)
        time.sleep(.55)
        overview_shown = capture("overview-opened", region=overview_area)
        overview_delta = pixel_difference(overview_shown, overview_idle)
        assert overview_delta > 5, f"Window overview has insufficient pixel contrast: {overview_delta}"
        observations["overview_escape"] = levels(
            record("overview-escape", lambda: key(1), region=overview_area), overview_idle, overview_delta)

        settings.write_text(json.dumps({**palette, "animation": 5}))
        time.sleep(1.3)
        observations["reduced_open"] = levels(record("reduced-open", toggle, seconds=.28))
        observations["reduced_close"] = levels(record("reduced-close", lambda: key(1), seconds=.28))

    (artifacts / "result.json").write_text(json.dumps(observations, indent=2) + "\n")
    assert observations["adjacent_received"].count("\x1b[<") == 2, observations["adjacent_received"]
    for phase in ("opening", "escape", "outside", "overview_escape"):
        frames = observations[phase]
        assert len({round(frame["opacity"], 2) for frame in intermediate(frames)}) >= 3, (phase, frames)
        expected = 1.0 if phase == "opening" else 0.0
        assert abs(frames[-1]["opacity"] - expected) < .04, (phase, frames[-1])
    close_level = observations["reversing_close"][-1]["opacity"]
    assert .08 < close_level < .88, observations["reversing_close"]
    reopen = observations["reopen"]
    assert abs(close_level - reopen[0]["opacity"]) < .25, (close_level, reopen)
    assert reopen[-1]["opacity"] > .96 and len(intermediate(reopen)) >= 2, reopen
    for phase in ("reduced_open", "reduced_close"):
        assert not intermediate(observations[phase]), (phase, observations[phase])
    assert observations["reduced_open"][-1]["opacity"] > .96
    assert observations["reduced_close"][-1]["opacity"] < .03


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    exercise(args.stage.resolve(), args.artifacts.resolve())
    print("Desktop popup motion passed")
