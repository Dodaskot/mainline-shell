#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Measure CSD SHM buffers and logical accessibility geometry on mixed-DPI outputs."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import subprocess

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


LEFT, RIGHT = "HEADLESS-2", "HEADLESS-1"
FILES = "org.dodaskot.MainlineShell.Files"
SIZE = (833, 702)
ID = r"[#@][0-9]+"


def committed_buffers(trace):
    toplevel = re.search(r"\.get_xdg_surface\(new id xdg_surface" + ID + r", (wl_surface" + ID + r")\)", trace)
    if not toplevel:
        return []
    surface = re.escape(toplevel[1])
    viewport_created = re.search(r"\.get_viewport\(new id (wp_viewport" + ID + r"), " + surface + r"\)", trace)
    viewport = re.escape(viewport_created[1]) if viewport_created else r"wp_viewport_that_does_not_exist"
    create = re.compile(r"\.create_buffer\(new id (wl_buffer" + ID + r"), [0-9]+, ([0-9]+), ([0-9]+),")
    attach = re.compile(surface + r"\.attach\((wl_buffer" + ID + r"), 0, 0\)")
    buffer_scale = re.compile(surface + r"\.set_buffer_scale\(([0-9]+)\)")
    destination = re.compile(viewport + r"\.set_destination\(([0-9]+), ([0-9]+)\)")
    preferred = re.compile(r"wp_fractional_scale_v1" + ID + r"\.preferred_scale\(([0-9]+)\)")
    buffers = {}
    frames = []
    pending = None
    scale = 1
    numerator = None
    logical = None
    for line in trace.splitlines():
        if match := create.search(line):
            buffers[match[1]] = tuple(map(int, match.groups()[1:]))
        elif match := attach.search(line):
            pending = buffers.get(match[1])
        elif match := buffer_scale.search(line):
            scale = int(match[1])
        elif match := destination.search(line):
            logical = tuple(map(int, match.groups()))
        elif match := preferred.search(line):
            numerator = int(match[1])
        elif pending and re.search(surface + r"\.commit\(\)", line):
            frames.append({"shm": pending, "buffer_scale": scale, "preferred_scale": numerator,
                           "destination": logical})
            pending = None
    return frames


def exercise(stage, artifacts, helper, fallback):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = Path(os.environ["HOME"])
    (home / "Downloads").mkdir()
    (home / "Downloads" / "Scale check.txt").write_text("Fractional-scale fixture.\n")
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    (config / "settings.json").write_text('{"theme":"daylight","language":0,"animation":5,"glass_motion":false}')
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if helper else "0",
               WLR_HEADLESS_OUTPUTS="2", GDK_BACKEND="wayland", GTK_USE_PORTAL="0")
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus",
                    "--object-path", "/org/a11y/bus", "--method", "org.freedesktop.DBus.Properties.Set",
                    "org.a11y.Status", "IsEnabled", "<true>"], env=env, capture_output=True, check=True, timeout=4)
    Atspi.init()
    root = Atspi.get_desktop(0)
    result = {"helper": helper, "fallback": fallback, "outputs": [], "phases": {}}
    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"], env,
                                              artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland", server)

        def run(*cmd):
            return subprocess.check_output(cmd, env=env, timeout=5)

        run("wlr-randr", "--output", LEFT, "--custom-mode", "2560x1440@60Hz", "--scale", "1.5", "--pos", "0,0",
            "--output", RIGHT, "--custom-mode", "1920x1080@60Hz", "--scale", "1.25", "--transform", "90",
            "--pos", "1706,0")
        control = lib / "mainline-desktop-control"
        run(control, "focus-output", LEFT)
        trace = artifacts / "files-wayland.log"
        files = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "files"],
                                            dict(env, MAINLINE_SHELL_SIZE="833x702", WAYLAND_DEBUG="client",
                                                 MAINLINE_SHELL_PROFILE="1"), trace))
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def state():
            return json.loads(run(control, "state"))

        def window(output):
            return next((entry for entry in state()["windows"]
                         if entry["app"] == FILES and entry["output"] == output and
                         (entry["rect"]["width"], entry["rect"]["height"]) == SIZE), None)

        def page():
            while GLib.MainContext.default().iteration(False):
                pass
            root.clear_cache()
            for n in range(root.get_child_count()):
                application = root.get_child_at_index(n)
                for frame in range(application.get_child_count()):
                    window = application.get_child_at_index(frame)
                    if window and window.get_name() == "Files":
                        window.clear_cache()
                        return window
            return None

        def item(name):
            window = page()
            if not window:
                return None
            boxes = []
            for index in range(window.get_child_count()):
                child = window.get_child_at_index(index)
                if child and child.get_name() == name:
                    box = child.get_extents(Atspi.CoordType.WINDOW)
                    if box.width > 0 and box.height > 0:
                        boxes.append([box.x, box.y, box.width, box.height])
            return min(boxes, key=lambda box: box[0], default=None)

        def folder(path):
            window = page()
            return window and window.get_description() == path

        def click(box, actual):
            x, y = box[0] + box[2] // 2, box[1] + box[3] // 2
            pointer.send(f"move {actual['x'] + x} {actual['y'] + y} 2570 1536")
            pointer.send("press")
            pointer.send("release")

        def move_sample(output, numerator, label, previous_frames=0):
            view = wait_for(lambda: window(output), f"native Files on {label}", files)
            desired = {"shm": tuple(size * 2 for size in SIZE) if fallback
                       else tuple((size * numerator + 60) // 120 for size in SIZE),
                       "buffer_scale": 2 if fallback else 1, "preferred_scale": None if fallback else numerator,
                       "destination": None if fallback else SIZE}
            def frame_sent():
                frames = committed_buffers(trace.read_text())
                return next((frame for frame in reversed(frames[0 if fallback else previous_frames:])
                             if frame == desired), None)
            frame = wait_for(frame_sent, f"{label} committed exact SHM, scale and viewport", files)
            back = wait_for(lambda: item("Back"), f"{label} Back accessible bounds", files)
            control_box = wait_for(lambda: item("New folder"), f"{label} New folder accessible bounds", files)
            assert back[3] == control_box[3] == 40, (back, control_box)
            wait_for(lambda: folder("~") and item("Actions for Downloads"), f"{label} root content ready", files)
            download = wait_for(lambda: item("Downloads"), f"{label} Downloads accessible bounds", files)
            click(download, view["rect"])
            wait_for(lambda: folder("~/Downloads") and item("Scale check.txt"), f"{label} pointer hits Downloads", files)
            click(back, view["rect"])
            wait_for(lambda: folder("~") and item("Actions for Downloads"), f"{label} pointer hits Back", files)
            run("grim", "-l", "1", "-o", output, artifacts / f"{label}.png")
            result["phases"][label] = {"geometry": view["rect"], "frame": frame, "controls": {
                "Back": back, "New folder": control_box}}

        move_sample(LEFT, 180, "qhd-150")
        result["outputs"] = state()["outputs"]
        recorded = len(committed_buffers(trace.read_text()))
        run(control, "window", str(window(LEFT)["id"]), "move", RIGHT)
        move_sample(RIGHT, 150, "portrait-125", recorded)
        recorded = len(committed_buffers(trace.read_text()))
        run(control, "window", str(window(RIGHT)["id"]), "move", LEFT)
        move_sample(LEFT, 180, "qhd-150-return", recorded)
        traffic = trace.read_text()
        if fallback:
            assert not re.search(r'\.bind\([0-9]+, "wp_fractional_scale_manager_v1"', traffic)
            assert ".get_viewport(" not in traffic
        else:
            assert re.search(r'\.bind\([0-9]+, "wp_fractional_scale_manager_v1"', traffic)
            assert re.search(r'\.bind\([0-9]+, "wp_viewporter"', traffic)
            assert ".get_fractional_scale(" in traffic and ".get_viewport(" in traffic
        cursor = re.findall(r"wl_pointer" + ID + r"\.set_cursor\([0-9]+, (wl_surface" + ID + r"),", traffic)
        assert cursor and re.search(re.escape(cursor[-1]) + r"\.set_buffer_scale\(2\)", traffic)
        result["independent_cursor_buffer_scale"] = 2
        if helper:
            assert "shell-profile glass frame=" in traffic and "CPU material fallback" not in traffic
        (artifacts / "results.json").write_text(json.dumps(result, indent=2) + "\n")

    mode = "integer fallback without fractional-scale" if fallback else "125%/150% SHM and viewport"
    print(f"PASS {mode}, mixed-output transfer, two 40 lp controls and pointer hitboxes")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--helper", action="store_true", help="use the packaged GPU glass helper")
    parser.add_argument("--fallback", action="store_true", help="expect a compositor without fractional-scale")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.helper, args.fallback)
