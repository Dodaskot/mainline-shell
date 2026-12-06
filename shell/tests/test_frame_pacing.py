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
from contextlib import ExitStack, closing, nullcontext
import json
import math
import os
from pathlib import Path
import re
from statistics import median, quantiles
import subprocess
import time

from private_bus import start_private_test
from test_mobile_rotation import delay_renderer
from test_motion_wayland import process, process_usage
from test_sway_session import VirtualPointer, wait_for

PRESENTED = re.compile(r"shell-profile presented frame=(\d+) flags=(\d+) commit_us=(\d+)[^\n]*"
                       r" present_ns=(\d+) refresh_ns=(\d+)")
MOTION_SAMPLE = re.compile(r"motion-sample frame=(\d+) azimuth=([\d.]+) elevation=([\d.]+) source=sysfs-raw")
SUBMIT = re.compile(r"shell-profile submit frame=(\d+) draw_us=(\d+) helper_us=(\d+) copy_us=(\d+) "
                    r"compose_us=(\d+) light_only=(\d)")
FOLDER_DRAG = re.compile(r"\[recovery-ui:scroll\] offset_px=(\d+) first_index=\d+ total=(\d+).*tap_suppressed=1")
FLING_START = re.compile(r"\[recovery-ui:kinetic-start\] surface=folders offset_px=(\d+) velocity_px_s=(-?[\d.]+)")
FLING_STOP = re.compile(r"\[recovery-ui:kinetic-stop\] surface=folders offset_px=(\d+) reason=settled frames=\d+ elapsed_ms=(\d+)")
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


def pacing(log, start, end, feedback_end=None):
    data = log.read_bytes()
    submits = [tuple(map(int, row)) for row in SUBMIT.findall(data[start:end].decode(errors="replace"))]
    rows = [tuple(map(int, row)) for row in PRESENTED.findall(data[start:feedback_end or end].decode(errors="replace"))]
    if feedback_end is not None:
        # A frame drawn before release can present after it. Attribute the
        # feedback to the phase that submitted the frame, by its sequence.
        frames = {row[0] for row in submits}
        rows = [row for row in rows if row[0] in frames]
    result = {"submitted": len(submits), "presented": len(rows),
              "light_only_submits": sum(row[5] for row in submits)}
    if submits:
        result["draw_ms"] = spread([row[1] / 1000 for row in submits])
        result["helper_ms"] = spread([row[2] / 1000 for row in submits])
        result["copy_ms"] = spread([row[3] / 1000 for row in submits])
        result["compose_ms"] = spread([row[4] / 1000 for row in submits])
        result["cpu_frame_ms"] = spread([sum(row[1:5]) / 1000 for row in submits])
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
    pss = {}
    for name, pid in pids.items():
        memory = Path(f"/proc/{pid}/smaps_rollup").read_text()
        pss[name] = int(re.search(r"^Pss:\s+(\d+) kB$", memory, re.M)[1])
    ticks = os.sysconf("SC_CLK_TCK")
    return {"elapsed_s": round(elapsed, 3),
            "cpu_pct": {name: round(100 * (after[name]["ticks"] - before[name]["ticks"]) / ticks / elapsed, 1)
                        for name in pids},
            "rss_kib": {name: after[name]["rss_kib"] for name in pids}, "pss_kib": pss}


def check_pointer_timestamps(pointer, log, shell, artifacts, env, start_offset):
    results = {}
    normal = [1000, 1020, 1040, 1060, 1080, 1095]
    wrap_press = (1 << 32) - 51
    rollover = [(wrap_press + stamp - normal[0]) & 0xFFFFFFFF for stamp in normal]
    backwards = [*normal[:4], 900, 905]
    paused = [*normal[:-1], 1250]
    for name, stamps, expect_inertia in (("normal", normal, True), ("rollover", rollover, True),
                                         ("backwards", backwards, False), ("after-backwards", normal, True),
                                         ("paused-release", paused, False)):
        pointer.send("move 270 920 540 1204")
        wait_for(lambda: re.search(r"wl_pointer#\d+\.enter\(", log.read_text(errors="replace")),
                 "pointer focused on the Files layer", shell)
        offset = log.stat().st_size
        pointer.send(f"time {stamps[0]} press")
        for i, stamp in enumerate(stamps[1:-1], 1):
            pointer.send(f"time {stamp} move 270 {920 - 60 * i} 540 1204")
        pointer.send(f"time {stamps[-1]} release")

        def completed():
            text = log.read_bytes()[offset:].decode(errors="replace")
            drag = FOLDER_DRAG.search(text)
            if not drag:
                return None
            if not expect_inertia:
                # The release is fully handled before the next submitted frame.
                return text if SUBMIT.search(text, drag.end()) else None
            return text if FLING_STOP.search(text, drag.end()) else None

        events = wait_for(completed, f"Files {name} timestamp gesture", shell)
        press = re.search(rf"wl_pointer#\d+\.button\(\d+, {stamps[0]}, 272, 1\)", events)
        assert press, events
        # A positioning motion can still be queued ahead of the timed press.
        seen = re.findall(r"wl_pointer#\d+\.(?:motion\((\d+),|button\(\d+, (\d+),)",
                          events[press.start():])
        assert [int(motion or button) for motion, button in seen] == stamps, seen
        drag = FOLDER_DRAG.search(events)
        release_offset = int(drag[1])
        assert release_offset - start_offset == 240, (name, start_offset, release_offset)
        begin = FLING_START.search(events)
        if not expect_inertia:
            assert begin is None, events
            settled = release_offset
            velocity = 0
        else:
            assert begin and int(begin[1]) == release_offset, events
            velocity = float(begin[2])
            settled = int(FLING_STOP.search(events)[1])
            assert settled - release_offset > 20, (name, release_offset, settled)
        results[name] = {"wire_timestamps_ms": stamps, "drag_px": release_offset - start_offset,
                         "velocity_px_s": velocity, "released_px": release_offset, "settled_px": settled}
        start_offset = settled
        subprocess.run(["grim", "-l", "1", artifacts / f"files-time-{name}.png"], env=env, check=True, timeout=5)

    assert results["rollover"]["velocity_px_s"] == results["normal"]["velocity_px_s"], results
    assert results["after-backwards"]["velocity_px_s"] == results["normal"]["velocity_px_s"], results
    return results


def exercise(stage, artifacts, gpu, duration, queued_fling=False, timestamp_regression=False,
             touch_compositor=None):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    home.mkdir()
    file_count = 100
    for index in range(file_count):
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
    if touch_compositor:
        touch_fifo = runtime / "fling-touch"
        os.mkfifo(touch_fifo, 0o600)
        env["MAINLINE_TEST_ROTATION_TOUCH_FIFO"] = str(touch_fifo)
    receipt = {"gpu": gpu, "output": {"mode": "1080x2408@60Hz", "scale": 2}, "scenarios": {}}

    with ExitStack() as stack:
        compositor_log = artifacts / "compositor.log"
        compositor = stack.enter_context(process(
            [touch_compositor or lib / "mainline-compositor", "--headless-test"], env, compositor_log))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()),
                                                       None), "private Wayland display", compositor)
        subprocess.run(["wlr-randr", "--output", "HEADLESS-1", "--custom-mode", "1080x2408@60Hz", "--scale", "2"],
                       env=env, check=True, timeout=5)
        log = artifacts / "renderer.log"
        shell_env = dict(env, MAINLINE_SHELL_PROFILE="1", MAINLINE_SHELL_IIO_ROOT=str(sensor_root))
        if queued_fling or timestamp_regression or touch_compositor:
            shell_env["WAYLAND_DEBUG"] = "client"
        shell = stack.enter_context(process([stage / "bin/mainline-shell", "--shell"], shell_env, log))
        wait_for(lambda: PRESENTED.search(log.read_text(errors="replace")), "first presented mobile frame", shell,
                 timeout=20)
        if gpu:
            wait_for(lambda: "glass on the GPU:" in log.read_text(errors="replace"), "GPU glass helper", shell, timeout=20)
        time.sleep(1.5)
        pids = {"renderer": shell.pid, "compositor": compositor.pid}
        if gpu:
            children = Path(f"/proc/{shell.pid}/task/{shell.pid}/children")
            def glass_helper():
                for child in children.read_text().split():
                    try:
                        if Path(os.readlink(f"/proc/{child}/exe")).name == "glass_gpu":
                            return int(child)
                    except FileNotFoundError:
                        continue
                return None
            pids["glass_helper"] = wait_for(glass_helper, "private GPU helper process", shell)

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

        # Measured resources on Home can update independently of animations.
        scenario("home-idle-resources", idle)
        scenario("tilt-live-light", tilt)

        # A CPU frame can settle within its light quantization step of neutral.
        tolerance = .05 if gpu else .25

        def neutral_light_presented():
            trace = log.read_text(errors="replace")
            samples = list(MOTION_SAMPLE.finditer(trace))
            if not samples:
                return None
            sample = samples[-1]
            frame, azimuth, elevation = sample.groups()
            if abs(float(azimuth) - 315) > tolerance or abs(float(elevation) - 45) > tolerance:
                return None
            return next((int(frame) for present in PRESENTED.finditer(trace, sample.end())
                         if present[1] == frame), None)

        # Sensor settling can continue after the last input and create another frame.
        receipt["neutral_light_presented"] = wait_for(neutral_light_presented, "presented neutral light", shell)

        Atspi.init()
        stack.callback(Atspi.exit)
        registry = Atspi.get_desktop(0)

        def find(parent, name):
            parent.clear_cache()
            return next((child for index in range(parent.get_child_count())
                         if (child := parent.get_child_at_index(index)) and child.get_name() == name), None)

        def control(page, name):
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                root = find(registry, "Mainline Shell")
                frame = find(root, page) if root else None
                return find(frame, name) if frame else None
            except GLib.Error:
                return None

        files = wait_for(lambda: control("Home", "Files"), "Home Files control", shell)
        assert files.do_action(0)
        wait_for(lambda: control("Files", "Pacing fixture 00.txt"), "overflowing Files list", shell)
        last_size, last_activity = log.stat().st_size, time.monotonic()

        def files_at_rest():
            nonlocal last_size, last_activity
            size = log.stat().st_size
            if size != last_size:
                last_size, last_activity = size, time.monotonic()
            return time.monotonic() - last_activity >= .4

        wait_for(files_at_rest, "static Files paint has settled", shell)
        scenario("idle", idle)
        subprocess.run(["grim", "-l", "1", artifacts / "files-before-fling.png"], env=env, check=True, timeout=5)

        if touch_compositor:
            wait_for(lambda: ".get_touch(" in log.read_text(errors="replace"),
                     "renderer bound the fixture's wl_touch", shell)
            touch_fd = os.open(touch_fifo, os.O_WRONLY | os.O_NONBLOCK)
            stack.callback(os.close, touch_fd)

            def touch(action, y=None):
                position = "" if y is None else f" 0.5 {y / 1204:.10f}"
                os.write(touch_fd, f"{action}{position}\n".encode())

            def press(y):
                touch("down", y)

            def motion(y):
                touch("motion", y)

            def release():
                offset = compositor_log.stat().st_size
                touch("up")
                wait_for(lambda: b"rotation touch fixture up\n" in compositor_log.read_bytes()[offset:],
                         "compositor processed fixture touch up", compositor)
        else:
            pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

            def press(_y):
                pointer.send("press")

            def motion(y):
                pointer.send(f"move 270 {y} 540 1204")

            def release():
                pointer.send("release")

        flings = []

        def fling():
            for number, direction in enumerate((1, -1, 1), 1):
                first_y = 920 if direction > 0 else 380
                if not touch_compositor:
                    motion(first_y)
                held_start = log.stat().st_size
                pressed_ns = time.monotonic_ns()
                press(first_y)

                def move_steps(first, last, interval):
                    for step in range(first, last + 1):
                        motion(first_y - direction * 45 * step)
                        if step < 12 or queued_fling:
                            time.sleep(interval)

                move_steps(1, 7, .055)
                pending = delay_renderer(shell.pid, shell) if queued_fling else nullcontext()
                with pending:
                    move_steps(8, 12, .025 if queued_fling else .055)
                    held_end = log.stat().st_size
                    released_ns = time.monotonic_ns()
                    release()

                def settled():
                    tail = log.read_bytes()[held_end:].decode(errors="replace")
                    return FLING_STOP.search(tail)

                stop = wait_for(settled, f"Files fling {number} settled", shell)
                feedback_end = log.stat().st_size
                text = log.read_bytes()[held_end:feedback_end].decode(errors="replace")
                drag = FOLDER_DRAG.search(text)
                begin = FLING_START.search(text)
                assert drag and begin and int(drag[2]) == file_count, text
                assert drag[1] == begin[1], (drag.groups(), begin.groups())
                start_px, end_px = int(begin[1]), int(stop[1])
                assert direction * (end_px - start_px) > 20, (start_px, end_px, direction)
                held = pacing(log, held_start, held_end, feedback_end)
                released = pacing(log, held_end, feedback_end, feedback_end)
                assert held["presented"] and released["presented"], (held, released)
                assert held.get("monotonic", True) and released.get("monotonic", True), (held, released)
                flings.append({"direction": direction, "press_ns": pressed_ns, "release_ns": released_ns,
                               "release_offset_px": start_px, "settled_offset_px": end_px,
                               "initial_velocity_px_s": float(begin[2]), "inertia_elapsed_ms": int(stop[2]),
                               "log_offsets": [held_start, held_end, feedback_end],
                               "drag": held, "inertia": released})
                if touch_compositor:
                    wire = log.read_bytes()[held_start:feedback_end].decode(errors="replace")
                    touch_events = r"wl_touch[#@]\d+\.(down|motion|up|cancel)\("
                    events = re.findall(touch_events, wire)
                    assert events == ["down", *(["motion"] * 12), "up"], events
                    samples = [int(stamp) for stamp in re.findall(r"wl_touch[#@]\d+\.motion\((\d+),", wire)]
                    span = (samples[-1] - samples[-5]) & 0xFFFFFFFF
                    if queued_fling:
                        resumed = re.findall(touch_events, text)
                        assert resumed[-6:] == ["motion"] * 5 + ["up"] and span >= 60, (resumed, samples)
                    flings[-1]["last_five_wayland_motion_span_ms"] = span
                subprocess.run(["grim", "-l", "1", artifacts / f"files-fling-{number}.png"],
                               env=env, check=True, timeout=5)

        gesture = "touch-fling" if touch_compositor else "pointer-fling"
        scenario(gesture, fling)
        receipt["scenarios"][gesture].update(surface="Files", fixture_rows=file_count,
                                             queued_fling=queued_fling, flings=flings)
        if timestamp_regression:
            receipt["timestamp_regression"] = check_pointer_timestamps(
                pointer, log, shell, artifacts, env, flings[-1]["settled_offset_px"])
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
    parser.add_argument("--queued-fling", action="store_true",
                        help="deliver the end of each gesture while the private renderer is paused")
    parser.add_argument("--timestamp-regression", action="store_true",
                        help="exercise modulo-32-bit and backwards timestamps on the Files layer")
    parser.add_argument("--touch-compositor", type=Path,
                        help="inject gestures through the .protocols/mobile-rotation-touch test compositor")
    parser.add_argument("--duration", type=float, default=3.0, help="seconds per continuous motion")
    args = parser.parse_args()
    if args.touch_compositor and args.timestamp_regression:
        parser.error("--timestamp-regression uses the virtual pointer")
    args.artifacts.mkdir(parents=True, exist_ok=True)
    receipt = exercise(args.stage.resolve(), args.artifacts.resolve(), args.gpu, args.duration,
                       args.queued_fling, args.timestamp_regression,
                       args.touch_compositor.resolve() if args.touch_compositor else None)
    (args.artifacts / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps(receipt))
