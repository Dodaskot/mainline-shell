#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify that the mobile layer submits native-sized pixels at fractional DPI."""
import argparse
from contextlib import ExitStack, closing
import json
import math
import os
from pathlib import Path
import re
import subprocess

from PIL import Image, ImageStat

from private_bus import start_private_test
from test_desktop_fractional_scale import ID, committed_buffers
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


def exercise(stage, artifacts, gpu, maximum_startup):
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell/settings.json"
    settings.parent.mkdir(parents=True)
    settings.write_text(json.dumps({"theme": "daylight", "language": 0, "glass_motion": False,
                                    "effects": 2 if maximum_startup else 1}))
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_SESSION_PROFILE="mobile", MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if gpu else "0",
               MAINLINE_SHELL_PROFILE="1", WLR_HEADLESS_OUTPUTS="1",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    if maximum_startup:
        env["A22X_GPU_PANES"] = "1"
        fixture = Path(env["HOME"]) / "Native scale.txt"
        fixture.write_text("Visible file on the native optical grid.\n")
    trace = artifacts / "shell.log"
    phases = {}
    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                             env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*")
                                                       if p.is_socket()), None), "private Wayland", server)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=6)

        def resize(scale, mode, transform):
            run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", f"{mode[0]}x{mode[1]}@60Hz",
                "--scale", str(scale), "--transform", transform)

        def surface(log):
            layer = re.search(r'\.get_layer_surface\(new id zwlr_layer_surface_v1' + ID
                              + r', (wl_surface' + ID + r'), [^\n]+, "mainline-shell"\)', log)
            return layer[1] if layer else None

        def frames():
            log = trace.read_text(errors="replace")
            page = surface(log)
            return committed_buffers(log, page) if page else []

        def capture(name, wanted):
            path = artifacts / f"{name}.png"

            def painted():
                run("grim", "-o", "HEADLESS-1", path)
                with Image.open(path) as image:
                    if image.size != wanted:
                        return None
                    # Check all four areas of the presented frame so a black page
                    # or a truncated rotation buffer can't serve as evidence.
                    w, h = image.size
                    return image.size if all(ImageStat.Stat(image.crop(
                        (x, y, x + w // 4, y + h // 4)).convert("L")).mean[0] > 45
                        for x in (0, 3 * w // 4) for y in (0, 3 * h // 4)) else None

            wait_for(painted, f"painted {name}", shell)

        # Use odd logical extents to exercise the edge where configure sizes
        # round to the nearest pixel while the source canvas floors them.
        logical = (543, 1203) if maximum_startup else (540, 1200)
        cold_scale = maximum_startup or 1.25
        cold_mode = tuple(math.floor(extent * cold_scale + .5) for extent in logical)
        resize(cold_scale, cold_mode, "normal")
        shell = stack.enter_context(process([stage / "bin/mainline-shell", "--shell"],
                                            dict(env, WAYLAND_DEBUG="client"), trace))
        cold_name = f"{round(cold_scale * 100)}-cold"
        cold = (cold_name, cold_scale, cold_mode, "normal", logical)
        steps = (cold,) if maximum_startup else (
            cold,
            ("150", 1.5, (810, 1800), "normal", (540, 1200)),
            ("150-90", 1.5, (810, 1800), "90", (1200, 540)),
            ("125-270", 1.25, (675, 1500), "270", (1200, 540)),
            ("200", 2, (1080, 2400), "normal", (540, 1200)),
            ("100", 1, (540, 1200), "normal", (540, 1200)),
        )
        for name, scale, mode, transform, logical in steps:
            start = 0
            if name != cold_name:
                start = len(frames())
                resize(scale, mode, transform)
            pixels = mode if transform == "normal" else mode[::-1]
            expected = {"shm": pixels, "buffer_scale": 1, "preferred_scale": round(scale * 120),
                        "destination": logical}
            phases[name] = wait_for(lambda: expected if expected in frames()[start:] else None,
                                    f"{name} native {expected}", shell)
            capture(name, pixels)

        if maximum_startup:
            rows = math.floor(logical[1] * cold_scale)

            def optical_frame():
                log = trace.read_text()
                assert "CPU material fallback" not in log
                pane = re.search(r"gg-panes count=[1-9]\d* unit=(\d+\.\d+)", log)
                frame = re.search(r"shell-profile glass frame=[^\n]+ requested_rows=(\d+)", log)
                return {"painted_rows": int(frame[1]), "canvas_scale": float(pane[1])} if pane and frame else None

            phases["maximum"] = wait_for(optical_frame, "Maximum panes and helper rows", shell)
            capture("maximum-home", cold_mode)
            (artifacts / "receipt.json").write_text(json.dumps(phases, indent=2) + "\n")
            assert phases["maximum"] == {"painted_rows": rows, "canvas_scale": cold_scale}, phases

            import gi
            gi.require_version("Atspi", "2.0")
            from gi.repository import Atspi, GLib

            Atspi.init()

            def child(parent, name):
                if parent is None:
                    return None
                parent.clear_cache()
                try:
                    return next((node for index in range(parent.get_child_count())
                                 if (node := parent.get_child_at_index(index)) and node.get_name() == name), None)
                except GLib.Error:
                    return None

            app = wait_for(lambda: child(Atspi.get_desktop(0), "Mainline Shell"), "Mainline accessibility", shell)
            files = wait_for(lambda: child(child(app, "Home"), "Files"), "Home Files button", shell)
            offset = len(trace.read_text())
            assert files.do_action(0)
            sort = wait_for(lambda: child(child(app, "Files"), "Sort by"), "Files toolbar", shell)
            wait_for(lambda: child(child(app, "Files"), fixture.name), "painted file row", shell)
            sort_height = sort.get_extents(Atspi.CoordType.WINDOW).height
            assert sort_height == 48, sort_height
            wait_for(lambda: "shell-profile glass frame=" in trace.read_text()[offset:],
                     "Maximum frame on Files", shell)
            capture("maximum-files", cold_mode)
            phases["maximum-files"] = {"row": fixture.name, "sort_height_lp": sort_height}
            (artifacts / "receipt.json").write_text(json.dumps(phases, indent=2) + "\n")
            return

        resize(1.25, (675, 1500), "normal")
        client = stack.enter_context(process(["foot", "--title", "Mobile DPI fixture", "/bin/sh"], env,
                                              artifacts / "foot.log"))
        def strip(numerator, pixels, start=0):
            return next((frame for frame in reversed(frames()[start:])
                         if frame["preferred_scale"] == numerator and frame["shm"] == pixels
                         and frame["buffer_scale"] == 1 and frame["destination"]
                         and frame["destination"][0] == 540 and 0 < frame["destination"][1] < 1200), None)

        dock = wait_for(lambda: strip(150, (675, 1500)), "the fractional dock strip over Foot", shell)
        assert client.poll() is None
        run("grim", "-o", "HEADLESS-1", artifacts / "125-strip.png")
        start = len(frames())
        resize(1.5, (810, 1800), "normal")
        resized_dock = wait_for(lambda: strip(180, (810, 1800), start), "rescaled dock while Foot is open", shell)
        assert dock["destination"] == resized_dock["destination"]
        run("grim", "-o", "HEADLESS-1", artifacts / "150-strip.png")
        # The Home key is at the left of the mobile dock.
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        start = len(frames())
        traffic = trace.read_text()
        enter = re.compile(r"wl_pointer" + ID + r"\.enter\(\d+, " + re.escape(surface(traffic)) + r",")
        offset = len(traffic)
        pointer.send("move 36 1156 540 1200")
        wait_for(lambda: enter.search(trace.read_text()[offset:]), "pointer on the resized dock", shell)
        pointer.send("press")
        pointer.send("release")
        full = phases["150"]
        wait_for(lambda: full if full in frames()[start:] else None, "Home after clicking the strip", shell)
        capture("150-home-from-strip", (810, 1800))
        phases["125-strip"] = dock
        phases["150-strip"] = resized_dock
        if gpu:
            log = trace.read_text()
            assert "shell-profile glass frame=" in log and "CPU material fallback" not in log
    (artifacts / "receipt.json").write_text(json.dumps(phases, indent=2) + "\n")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--gpu", action="store_true", help="use the staged glass helper")
    parser.add_argument("--maximum-startup", type=float, choices=(1., 1.25, 1.5, 2.),
                        help="also require native Maximum helper input at a fresh output scale")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.gpu or bool(args.maximum_startup),
             args.maximum_startup)
