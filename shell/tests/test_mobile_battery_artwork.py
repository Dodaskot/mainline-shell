#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify mobile charging artwork over the isolated controls socket."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import re
import select
import socket
import subprocess
import sys
import tempfile
import time


def provide_controls():
    pending = Path(os.environ["MAINLINE_BATTERY_FIXTURE"])
    ack = pending.with_suffix(".ack")
    with socket.socket(fileno=0) as channel:
        previous = None
        while True:
            readable, _, _ = select.select([channel], [], [], .03)
            if readable and not channel.recv(512):
                return
            data = pending.read_bytes()
            if readable or previous != data:
                # The renderer uses the real controls protocol; the battery
                # values come from the test, not the host's power provider.
                before = time.monotonic_ns()
                channel.sendall(data)
                temp = ack.with_suffix(".ack.new")
                temp.write_text(json.dumps({"state": json.loads(data), "sent_ns": before}))
                temp.replace(ack)
                previous = data


# The controls subprocess only needs the standard library.
if __name__ == "__main__" and sys.argv[1:] == ["--socket"]:
    provide_controls()
    sys.exit(0)


from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import wait_for


def exercise(stage, out, vector, gpu, theme):
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    lib = stage / "lib/mainline-shell"
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True, exist_ok=True)
    (config / "settings.json").write_text(json.dumps(
        {"theme": theme, "glass_motion": False, "effects": 2 if gpu else 1}))
    with tempfile.TemporaryDirectory(prefix="mainline-battery-") as directory, ExitStack() as stack:
        private_lib = Path(directory)
        for path in lib.iterdir():
            if path.name != "controls.py":
                (private_lib / path.name).symlink_to(path)
        (private_lib / "controls.py").symlink_to(Path(__file__).resolve())
        pending = private_lib / "battery.json"
        pending.write_text('{"battery":null}')
        log = out / "shell.log"
        material = out / "material.log"
        env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(private_lib), MAINLINE_SHELL_DIRECT="1",
                   MAINLINE_SHELL_SESSION_PROFILE="mobile", MAINLINE_SHELL_GPU="0", MAINLINE_SHELL_PROFILE="1",
                   MAINLINE_MATERIAL_TRACE=str(material), MAINLINE_BATTERY_FIXTURE=str(pending),
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", WLR_HEADLESS_OUTPUTS="1")
        if vector:
            env["MAINLINE_MATERIAL_ASSETS"] = "off"
        if gpu:
            env.update(MAINLINE_SHELL_GPU=str(lib / "glass_gpu"), A22X_GPU_PANES="1")
        comp = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                           env, out / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()),
                                                       None), "private display", comp)

        def resize(scale):
            w, h = round(360 * scale), round(640 * scale)
            subprocess.run(["wlr-randr", "--output", "HEADLESS-1", "--custom-mode",
                            f"{w}x{h}@60Hz", "--scale", str(scale)], env=env, check=True, timeout=5)
            return (w, h)

        resize(2)
        shell = stack.enter_context(process([stage / "bin/mainline-shell", "--shell"], env, log))
        runs = {}
        for scale in (2, 1, 1.25, 1.5):
            size = resize(scale)
            captures = {}
            for label, battery in (
                ("absent", None), ("normal", {"percent": 67, "charging": False}),
                ("charging", {"percent": 67, "charging": True}),
                ("low", {"percent": 19, "charging": False}),
                ("next", {"percent": 20, "charging": False}),
                ("absent-return", None),
            ):
                offset = material.stat().st_size if material.exists() else 0
                expected = {"battery": battery, "serial": f"{scale}-{label}"}
                temp = pending.with_suffix(".new")
                temp.write_text(json.dumps(expected))
                temp.replace(pending)

                def delivered():
                    ack = pending.with_suffix(".ack")
                    if not ack.exists():
                        return None
                    value = json.loads(ack.read_text())
                    return value["sent_ns"] if value["state"] == expected else None

                sent = wait_for(delivered, f"controls sent {label}", shell)
                def presented():
                    trace = log.read_text()
                    for frame, ns in re.findall(r"^shell-profile presented frame=(\d+).* present_ns=(\d+)", trace, re.M):
                        if int(ns) < sent:
                            continue
                        if not gpu or re.search(rf"^shell-profile glass frame={frame} .*"
                                                rf"requested_rows={size[1]} .*canvas_scale={round(120 * scale)} ",
                                                trace, re.M):
                            return int(frame)
                    return None

                wait_for(presented, f"frame presented after {label} at {scale}×", shell)
                path = out / f"{round(scale * 100)}-{label}.png"

                def painted():
                    subprocess.run(["grim", "-o", "HEADLESS-1", path], env=env, check=True, timeout=5)
                    with Image.open(path) as frame:
                        if frame.size == size:
                            box = tuple(round(v * scale) for v in (316, 4, 346, 35))
                            return frame.crop(box).convert("RGB")
                    return None

                patch = wait_for(painted, f"painted {size} {label}", shell)
                trace = material.read_text()[offset:] if material.exists() else ""
                icons = sorted(set(line for line in trace.splitlines() if line.startswith("battery-")))
                captures[label] = (patch, icons)

            def delta(first, second):
                return sum(ImageChops.difference(captures[first][0], captures[second][0]).convert("L").histogram()[5:])

            runs[str(scale)] = {"size_px": size, "artwork": {key: value[1] for key, value in captures.items()},
                                "normal_pixels": delta("absent", "normal"),
                                "charging_pixels": delta("normal", "charging"),
                                "low_boundary_pixels": delta("low", "next"),
                                "hidden_pixels": delta("absent", "absent-return")}

        (out / "receipt.json").write_text(json.dumps(runs, indent=2) + "\n")
        for scale, row in runs.items():
            assert row["normal_pixels"] > 50 and row["charging_pixels"] > 20 and row["low_boundary_pixels"] > 20, row
            assert row["hidden_pixels"] == 0, row
            if not vector:
                size = round(24 * float(scale))
                for label, name in (("normal", "battery-70"), ("charging", "battery-70-charging"),
                                    ("low", "battery-10"), ("next", "battery-20")):
                    assert f"{name} {size} {size} compact hit" in row["artwork"][label], row
                assert not row["artwork"]["absent"], row


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--vector", action="store_true", help="Disable the icon pack to exercise the vector path")
    parser.add_argument("--gpu", action="store_true", help="Verify each state in a presented Maximum glass frame")
    parser.add_argument("--theme", default="daylight", choices=("daylight", "graphite", "aurora", "amoled"))
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.vector, args.gpu, args.theme)
