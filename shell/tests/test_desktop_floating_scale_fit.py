#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Keep a native floating client in its workarea after a fractional-scale reflow."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import re
import subprocess

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import wait_for


OUTPUT = "HEADLESS-2"
APP = "org.dodaskot.MainlineShell.ScaleObserver"


def exercise(stage, out):
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    lib = stage / "lib/mainline-shell"
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_GPU="0", WLR_HEADLESS_OUTPUTS="2",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", GDK_BACKEND="wayland")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                 env, out / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland", compositor)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=6)

        def state():
            return json.loads(run(lib / "mainline-desktop-control", "state"))

        def window():
            return next((entry for entry in state()["windows"] if entry["app"] == APP and entry["rect"]["width"]), None)

        def output():
            return next(entry for entry in state()["outputs"] if entry["name"] == OUTPUT)

        run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", "2560x1440@60Hz", "--pos", "0,0",
            "--output", OUTPUT, "--custom-mode", "1920x1080@60Hz", "--transform", "90", "--pos", "2560,0", "--scale", "1.25")
        chrome = stack.enter_context(process([lib / "native-session-start"], env, out / "chrome.log"))
        wait_for(lambda: output()["rect"]["width"] == 864, "portrait at 125%", chrome)
        run(lib / "mainline-desktop-control", "focus-output", OUTPUT)
        trace = out / "foot-wayland.log"
        terminal = stack.enter_context(process(["foot", "-a", APP, "--title", "Fractional-scale observer", "sleep", "75"],
                                               dict(env, WAYLAND_DEBUG="client"), trace))
        def committed(scale):
            events = trace.read_text().split(f"preferred_scale({scale})")
            if len(events) < 2:
                return None
            geometry = re.search(r"set_window_geometry\(\d+, \d+, (\d+), (\d+)\)", events[-1])
            view = window()
            if geometry and view and (view["rect"]["width"], view["rect"]["height"]) == tuple(map(int, geometry.groups())):
                return view
            return None

        initial = wait_for(lambda: committed(150), "initial 125% cell metrics committed", terminal)
        assert initial["output"] == OUTPUT and not initial["maximized"]
        run("grim", "-o", OUTPUT, out / "01-initial-125.png")
        run("wlr-randr", "--output", OUTPUT, "--scale", "1.5")
        wait_for(lambda: output()["rect"]["width"] == 720, "portrait workarea at 150%", terminal)
        resized = wait_for(lambda: committed(180), "150% cell metrics committed", terminal)
        right = output()["rect"]
        run("grim", "-o", OUTPUT, out / "02-reflow-150.png")
        rect = resized["rect"]
        (out / "receipt.json").write_text(json.dumps({"initial": initial, "resized": resized, "output": right}, indent=2)+"\n")
        assert resized["id"] == initial["id"] and resized["output"] == OUTPUT and not resized["maximized"]
        assert resized["rect"]["width"] != initial["rect"]["width"], "fixture didn't change its cell-derived width"
        assert right["x"] <= rect["x"] and rect["x"] + rect["width"] <= right["x"] + right["width"], (resized, right)
    print("PASS floating Wayland client stays contained after its fractional-scale size commit")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve())
