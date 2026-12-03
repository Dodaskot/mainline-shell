#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Measure presented-frame pacing of the mobile shell on the native compositor.

The renderer's opt-in profile (MAINLINE_SHELL_PROFILE=1) prints one
wp_presentation_feedback timestamp per committed buffer. This test drives two
continuous motions on a private headless output and reports the intervals
between consecutive presented frames, missed refresh periods and CPU/RSS of
the renderer and compositor. A headless output paces frames with a software
timer, so the result describes the client and compositor in an isolated
session, not a physical panel.
"""
import argparse
from contextlib import ExitStack, closing
import json
import math
import os
from pathlib import Path
import re
from statistics import median, quantiles
import subprocess
import time

from private_bus import start_private_test
from test_motion_wayland import process, process_usage
from test_sway_session import VirtualPointer, wait_for

PRESENTED = re.compile(r"shell-profile presented frame=(\d+) flags=(\d+) commit_us=(\d+)[^\n]*"
                       r" present_ns=(\d+) refresh_ns=(\d+)")
SUBMIT = re.compile(r"shell-profile submit frame=\d+ draw_us=(\d+) helper_us=(\d+) copy_us=(\d+) "
                    r"compose_us=(\d+) light_only=(\d)")
# Presented frames further apart than this belong to separate motions.
BURST_GAP_MS = 250
# Gravity along -z with a small left/right tilt. Kept below 20 degrees so the
# compositor's orientation policy can never rotate the output during the run.
TILT_RAW = 2800
GRAVITY_RAW = 9807


def spread(values, digits=3):
    cuts = quantiles(values, n=100, method="inclusive") if len(values) >= 2 else values * 99
    return {"median": round(median(values), digits), "p95": round(cuts[94], digits),
            "p99": round(cuts[98], digits), "max": round(max(values), digits)}


def pacing(log, start, end):
    text = log.read_bytes()[start:end].decode(errors="replace")
    rows = [tuple(map(int, row)) for row in PRESENTED.findall(text)]
    submits = [tuple(map(int, row)) for row in SUBMIT.findall(text)]
    result = {"submitted": len(submits), "presented": len(rows),
              "light_only_submits": sum(row[4] for row in submits)}
    if submits:
        result["draw_ms"] = spread([row[0] / 1000 for row in submits])
        result["compose_ms"] = spread([row[3] / 1000 for row in submits])
        result["cpu_frame_ms"] = spread([(row[0] + row[1] + row[2] + row[3]) / 1000 for row in submits])
    if len(rows) < 3:
        return result
    times = [row[3] for row in rows]
    refresh = median(row[4] for row in rows if row[4]) if any(row[4] for row in rows) else 0
    gaps = [(b - a) / 1e6 for a, b in zip(times, times[1:])]
    # Pace only within continuous motions: a pause between two flings is not a late frame.
    intervals = [gap for gap in gaps if gap <= BURST_GAP_MS]
    result["bursts"] = 1 + sum(gap > BURST_GAP_MS for gap in gaps)
    if len(intervals) < 2:
        return result
    commits = [row[2] / 1000 for row in rows]
    result.update(
        refresh_ms=round(refresh / 1e6, 3), flags=sorted({row[1] for row in rows}),
        span_ms=round((times[-1] - times[0]) / 1e6, 1),
        fps_in_motion=round(1000 * len(intervals) / sum(intervals), 2),
        interval_ms={**spread(intervals), "min": round(min(intervals), 3)},
        commit_to_present_ms=spread(commits))
    if refresh:
        periods = [interval / (refresh / 1e6) for interval in intervals]
        result["missed_refresh_periods"] = sum(max(0, round(p) - 1) for p in periods)
        result["late_intervals_over_1_5_refresh"] = sum(1 for p in periods if p > 1.5)
    else:
        # wlroots' headless backend reports presentation at commit time with refresh 0.
        result["refresh_note"] = "output reported no refresh period; intervals are client-paced"
    result["monotonic"] = all(a < b for a, b in zip(times, times[1:]))
    return result


def usage_window(pids, action):
    before = {name: process_usage(pid) for name, pid in pids.items()}
    began = time.monotonic()
    action()
    elapsed = time.monotonic() - began
    after = {name: process_usage(pid) for name, pid in pids.items()}
    ticks = os.sysconf("SC_CLK_TCK")
    return {"elapsed_s": round(elapsed, 3),
            "cpu_pct": {name: round(100 * (after[name]["ticks"] - before[name]["ticks"]) / ticks / elapsed, 1)
                        for name in pids},
            "rss_kib": {name: after[name]["rss_kib"] for name in pids}}


def exercise(stage, artifacts, gpu, duration):
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    home.mkdir()
    for index in range(60):
        (home / f"Pacing fixture {index:02d}.txt").write_text(f"Line {index}\n")
    sensor_root = runtime / "iio"
    device = sensor_root / "iio:device0"
    device.mkdir(parents=True)
    for key, value in {"label": "accel-display", "in_accel_scale": "0.001", "in_accel_x_raw": "0",
                       "in_accel_y_raw": "0", "in_accel_z_raw": str(GRAVITY_RAW)}.items():
        (device / key).write_text(value + "\n")
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    (config / "settings.json").write_text(json.dumps({"theme": "daylight", "language": 0, "animation": 5,
                                                      "effects": 2, "glass_motion": True, "glass_gpu": gpu}))
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if gpu else "0", MAINLINE_SHELL_HELPER=str(lib / "desktop.py"),
               MAINLINE_SHELL_SESSION_PROFILE="mobile", WLR_HEADLESS_OUTPUTS="1", LC_ALL="C.UTF-8", LANGUAGE="en",
               GTK_USE_PORTAL="0", DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    env.pop("WAYLAND_DEBUG", None)
    receipt = {"gpu": gpu, "output": {"mode": "1080x2408@60Hz", "scale": 2}, "scenarios": {}}

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"], env,
                                                 artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()),
                                                       None), "private Wayland display", compositor)
        subprocess.run(["wlr-randr", "--output", "HEADLESS-1", "--custom-mode", "1080x2408@60Hz", "--scale", "2"],
                       env=env, check=True, timeout=5)
        log = artifacts / "renderer.log"
        shell = stack.enter_context(process([stage / "bin/mainline-shell", "--shell"],
                                            dict(env, MAINLINE_SHELL_PROFILE="1", MAINLINE_SHELL_IIO_ROOT=str(sensor_root)),
                                            log))
        wait_for(lambda: PRESENTED.search(log.read_text(errors="replace")), "first presented mobile frame", shell,
                 timeout=20)
        if gpu:
            wait_for(lambda: "glass on the GPU:" in log.read_text(errors="replace"), "GPU glass helper", shell, timeout=20)
        time.sleep(1.5)
        pids = {"renderer": shell.pid, "compositor": compositor.pid}

        def scenario(name, action):
            start = log.stat().st_size
            usage = usage_window(pids, action)
            time.sleep(.25)  # let the last feedback events arrive
            receipt["scenarios"][name] = {**pacing(log, start, log.stat().st_size), **usage}
            subprocess.run(["grim", "-l", "1", artifacts / f"{name}.png"], env=env, check=True, timeout=5)

        def idle():
            time.sleep(duration / 2)

        def tilt():
            # Sweep left-right at 60 updates per second, like a hand-held phone.
            x_axis = device / "in_accel_x_raw"
            z_axis = device / "in_accel_z_raw"
            until = time.monotonic() + duration
            phase = 0.0
            while time.monotonic() < until:
                x = round(TILT_RAW * math.sin(phase))
                x_axis.write_text(f"{x}\n")
                z_axis.write_text(f"{round(math.sqrt(GRAVITY_RAW ** 2 - x ** 2))}\n")
                phase += 2 * math.pi / 90
                time.sleep(1 / 60)
            x_axis.write_text("0\n")
            z_axis.write_text(f"{GRAVITY_RAW}\n")

        scenario("idle", idle)
        scenario("tilt-live-light", tilt)

        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def fling():
            # Drag the Home body upwards quickly and let go, then watch the release motion.
            for _ in range(3):
                pointer.send("move 270 900 540 1204")
                pointer.send("press")
                for step in range(1, 9):
                    pointer.send(f"move 270 {900 - 60 * step} 540 1204")
                    time.sleep(.008)
                pointer.send("release")
                time.sleep(duration / 3)

        scenario("pointer-fling", fling)
        state = json.loads(subprocess.check_output([lib / "mainline-desktop-control", "state"], env=env, timeout=5))
        receipt["final_output"] = {key: state["outputs"][0].get(key) for key in ("rect", "scale", "transform")}
    scenarios = receipt["scenarios"]
    # Gates only for facts a headless output can show: no redraw loop at rest,
    # live light frames while the phone moves, ordered presentation, no rotation.
    assert scenarios["idle"]["submitted"] == 0, scenarios["idle"]
    assert scenarios["tilt-live-light"]["presented"] >= 10, scenarios["tilt-live-light"]
    assert all(entry.get("monotonic", True) for entry in scenarios.values()), scenarios
    assert receipt["final_output"]["transform"] == "normal", receipt["final_output"]
    return receipt


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--gpu", action="store_true", help="draw glass with the staged GPU helper")
    parser.add_argument("--duration", type=float, default=3.0, help="seconds per continuous motion")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    receipt = exercise(args.stage.resolve(), args.artifacts.resolve(), args.gpu, args.duration)
    (args.artifacts / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps(receipt))
