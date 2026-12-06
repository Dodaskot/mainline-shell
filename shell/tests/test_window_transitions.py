#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Sample real desktop toplevel transitions from private Wayland screencopy frames."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time

from PIL import Image

from test_motion_wayland import process
from test_sway_session import wait_for

ROOT = Path(__file__).resolve().parents[2]
COMPOSITOR = ROOT / "compositor/mainline-compositor"
CONTROL = ROOT / "compositor/mainline-desktop-control"

VETO_CLIENT = """import gi, sys
from pathlib import Path
gi.require_version("Gtk", "3.0")
from gi.repository import Gio, Gtk
app = Gtk.Application(application_id="org.mainline.CloseVeto", flags=Gio.ApplicationFlags.NON_UNIQUE)
def activate(app):
    window = Gtk.ApplicationWindow(application=app, title="Close confirmation fixture")
    window.set_default_size(360, 240)
    def retain_window(*event):
        with Path(sys.argv[1]).open("a") as log:
            log.write("close requested\\n")
        return True
    window.connect("delete-event", retain_window)
    window.show_all()
app.connect("activate", activate)
app.run([])
"""

def verify_veto(stack, control, env, compositor, output, runtime):
    requests = runtime / "close-requests"
    stack.enter_context(process([sys.executable, "-B", "-c", VETO_CLIENT, requests],
                                env, output / "close-veto.log"))

    def retained_window():
        return next((window for window in json.loads(control("state"))["windows"]
                     if window["title"] == "Close confirmation fixture"), None)

    window = wait_for(retained_window, "real close confirmation client", compositor)
    control("window", str(window["id"]), "close")
    wait_for(requests.exists, "client received XDG close", compositor)
    assert retained_window()["id"] == window["id"]
    time.sleep(.28)
    control("window", str(window["id"]), "close")
    wait_for(lambda: len(requests.read_text().splitlines()) == 2, "close retried after expiry", compositor)
    remaining = retained_window()
    assert remaining and remaining["rect"] == window["rect"] and not remaining["hidden"]
    return True


def record(env, directory, frames, stop, errors, region=None):
    try:
        while not stop.is_set():
            path = directory / f"{len(frames):04}.png"
            source = ["-g", region] if region else []
            subprocess.run(["grim", "-l", "0" if region else "1", *source, path],
                           env=env, check=True, timeout=3)
            frames.append((time.monotonic(), path))
    except (OSError, subprocess.SubprocessError) as error:
        errors.append(str(error))


def verify_focus(stack, control, env, compositor, output, reduced):
    directory = output / "focus-switch"
    directory.mkdir()

    def window(app):
        return next((row for row in json.loads(control("state"))["windows"] if row["app"] == app), None)

    colors = ("2077d4", "a92245")
    apps = ("org.mainline.FocusA", "org.mainline.FocusB")
    windows = []
    for app, color in zip(apps, colors):
        stack.enter_context(process(["foot", "-a", app, "-w", "480x320",
                                      "-o", f"colors-dark.background={color}", "sleep", "25"],
                                     env, directory / f"{color}.log"))
        windows.append(wait_for(lambda: window(app), f"mapped {app}", compositor))
    geometry = windows[0]["rect"]
    assert windows[1]["rect"] == geometry
    x = geometry["x"] + geometry["width"] // 2
    y = geometry["y"] + geometry["height"] // 2
    region = f"{x - 12},{y - 12} 24x24"
    time.sleep(.28)
    frames, errors, switches = [], [], []
    stop = threading.Event()
    photographer = threading.Thread(target=record, args=(env, directory, frames, stop, errors, region))
    photographer.start()
    try:
        wait_for(lambda: len(frames) >= 3, "stable overlapped windows", compositor)
        for index, delay in ((0, .28), (1, .06), (0, .28)):
            switches.append(time.monotonic())
            control("window", str(windows[index]["id"]), "focus")
            current = window(apps[index])
            assert current["focused"] and current["rect"] == geometry, current
            time.sleep(delay)
    finally:
        stop.set()
        photographer.join(5)
    assert not photographer.is_alive() and not errors, errors
    origin = switches[0]
    samples = []
    for timestamp, path in frames:
        with Image.open(path) as frame:
            samples.append({"ms": round((timestamp - origin) * 1000), "rgb": frame.convert("RGB").getpixel((12, 12))})
    a, b = [tuple(bytes.fromhex(color)) for color in colors]
    mixed = {tuple(sample["rgb"]) for sample in samples if sample["rgb"] not in (a, b)}
    assert samples[0]["rgb"] == b and samples[-1]["rgb"] == a, samples
    assert (not mixed) if reduced else len(mixed) >= 3, samples
    return {"same_window_geometry": geometry, "reduced_motion": reduced,
            "focus_events_ms": [round((stamp - origin) * 1000) for stamp in switches],
            "intermediate_colors": len(mixed), "frames": samples}


def run(output, disabled):
    output.mkdir()
    frames, errors, actions = [], [], {}
    veto_respected = False
    with tempfile.TemporaryDirectory(prefix="mainline-window-motion-") as directory, ExitStack() as stack:
        runtime = Path(directory)
        config = runtime / "config/mainline-shell"
        config.mkdir(parents=True)
        (config / "settings.json").write_text(json.dumps({"animation": "off" if disabled else "fade"}))
        (config / "desktop.json").write_text(json.dumps({"panel_defaults": {"motion_ms": 180}}))
        env = dict(os.environ, XDG_RUNTIME_DIR=str(runtime), XDG_CONFIG_HOME=str(config.parent),
                   XDG_CACHE_HOME=str(runtime / "cache"), XDG_DATA_HOME=str(runtime / "data"),
                   DBUS_SESSION_BUS_ADDRESS=f"unix:path={runtime}/absent",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system",
                   WLR_HEADLESS_OUTPUTS="1", LC_ALL="C.UTF-8")
        for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK", "I3SOCK",
                    "MAINLINE_SHELL_SESSION_PROFILE", "DBUS_STARTER_ADDRESS"):
            env.pop(key, None)
        compositor = stack.enter_context(process([COMPOSITOR, "--headless-test"], env, output / "compositor.log"))
        display = wait_for(lambda: next((path for path in runtime.glob("wayland-*") if path.is_socket()), None),
                           "private compositor display", compositor)
        env["WAYLAND_DISPLAY"] = display.name

        def control(*arguments):
            return subprocess.check_output([CONTROL, *arguments], env=env, text=True, timeout=2)

        def find_terminal():
            windows = json.loads(control("state"))["windows"]
            return next((window for window in windows if window["app"] == "org.mainline.MotionFixture"), None)

        def action(name, command):
            actions[name] = time.monotonic()
            control("window", str(window["id"]), command)

        # A continuous screencopy loop captures the actual client and compositor
        # commits throughout every action, including the surrounding idle frames.
        area = json.loads(control("state"))["outputs"][0]["rect"]
        sample = (area["x"] + area["width"] // 2 + 40, area["y"] + area["height"] // 2 + 40)
        region = f"{sample[0] - 12},{sample[1] - 12} 24x24"
        stop = threading.Event()
        photographer = threading.Thread(target=record, args=(env, output, frames, stop, errors, region))
        photographer.start()
        try:
            wait_for(lambda: len(frames) >= 3, "initial Wayland captures", compositor)
            actions["open"] = time.monotonic()
            terminal = stack.enter_context(process(
                ["foot", "-a", "org.mainline.MotionFixture", "-T", "Wayland motion fixture", "-w", "480x320",
                 "-o", "colors-dark.background=65c2dc", "sh", "-c",
                 "printf 'Native Wayland terminal\n'; sleep 25"],
                env, output / "terminal.log"))
            window = wait_for(find_terminal, "real Foot toplevel", compositor)
            time.sleep(.37)
            action("minimize", "minimize")
            minimized = find_terminal()
            assert minimized["hidden"] and minimized["id"] == window["id"]
            time.sleep(.35)
            action("restore", "focus")
            restored = find_terminal()
            assert not restored["hidden"] and restored["rect"] == window["rect"]
            time.sleep(.35)
            action("reverse_out", "minimize")
            time.sleep(.079)
            action("reverse_in", "focus")
            assert not find_terminal()["hidden"]
            time.sleep(.34)
            action("close", "close")
            wait_for(lambda: terminal.poll() is not None, "client handling XDG close", compositor)
            assert find_terminal() is None
            time.sleep(.34)
        finally:
            stop.set()
            photographer.join(5)
        assert not photographer.is_alive() and not errors, errors
        focus = verify_focus(stack, control, env, compositor, output, disabled)
        if not disabled:
            veto_respected = verify_veto(stack, control, env, compositor, output, runtime)

    x, y, width, height = (window["rect"][key] for key in ("x", "y", "width", "height"))
    assert x < sample[0] < x + width and y < sample[1] < y + height, (window, sample)
    colors = []
    start = frames[0][0]
    for timestamp, path in frames:
        with Image.open(path) as frame:
            value = frame.convert("RGB").getpixel((12, 12))
        colors.append({"ms": round((timestamp - start) * 1000, 3), "file": path.name, "blue": value[2]})
    times = {key: round((timestamp - start) * 1000, 3) for key, timestamp in actions.items()}
    peak = max(frame["blue"] for frame in colors)
    assert peak > 150, colors
    result = {"sample": sample, "actions_ms": times, "peak": peak, "frames": colors,
              "client_close_veto_respected": veto_respected, "focus_switch": focus}
    definitions = {
        "open": ("open", "minimize", True), "minimize": ("minimize", "restore", False),
        "restore": ("restore", "reverse_out", True), "close": ("close", None, False),
    }
    spans = {}
    for phase, (begin, end, increase) in definitions.items():
        finish = times[end] if end else colors[-1]["ms"] + 1
        values = [frame["blue"] for frame in colors if times[begin] <= frame["ms"] < finish]
        steps = sorted(set(value for value in values if 0 < value < peak))
        assert values and values[-1] == (peak if increase else 0), (phase, values)
        if disabled or phase in ("open", "close"):
            assert all((first <= second if increase else first >= second)
                       for first, second in zip(values, values[1:])), (phase, values)
            assert len(steps) == 0 if disabled else len(steps) >= 3, (phase, values)
        spans[phase] = {"samples": len(values), "distinct_intermediate_levels": len(steps), "values": values}
    reversal = [frame["blue"] for frame in colors if times["reverse_out"] <= frame["ms"] < times["close"]]
    assert reversal and reversal[-1] == peak and min(reversal) < peak, reversal
    # The picture can leave this point on the way to the dock. The spatial
    # regression tracks the complete window and its velocity across this turn.
    result["phases"], result["reversal"] = spans, reversal
    (output / "frames.json").write_text(json.dumps(result, indent=2) + "\n")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    for name, disabled in (("animated", False), ("reduced-motion", True)):
        trace = run(args.artifacts / name, disabled)
        print(name, {phase: values["distinct_intermediate_levels"]
                     for phase, values in trace["phases"].items()})
