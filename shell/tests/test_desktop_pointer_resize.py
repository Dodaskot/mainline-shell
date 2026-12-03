#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise all eight CSD resize handles with real Wayland pointer events."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import subprocess
import time

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


OUTPUT = "HEADLESS-1"
FILES = "org.dodaskot.MainlineShell.Files"
WIDTH, HEIGHT = 2560, 1440
BUTTON = r"wl_pointer[#@][0-9]+\.button\(([0-9]+), [0-9]+, 272, 1\)"
REQUEST = r"xdg_toplevel[#@][0-9]+\.resize\(wl_seat[#@][0-9]+, ([0-9]+), ([0-9]+)\)"
CURSOR = r"wl_pointer[#@][0-9]+\.set_cursor\([0-9]+, (wl_surface[#@][0-9]+),"


def exercise(stage, artifacts):
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    (config / "settings.json").write_text('{"theme":"daylight","language":0,"animation":5}')
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_GPU="0", WLR_HEADLESS_OUTPUTS="1",
               GDK_BACKEND="wayland", GTK_USE_PORTAL="0")
    result = {}
    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                             env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland", server)

        def run(*cmd):
            return subprocess.check_output(cmd, env=env, timeout=5)

        run("wlr-randr", "--output", OUTPUT, "--custom-mode", f"{WIDTH}x{HEIGHT}@60Hz")
        control = lib / "mainline-desktop-control"

        def window():
            state = json.loads(run(control, "state"))
            return next((entry for entry in state["windows"] if entry["app"] == FILES), None)

        def manage(action):
            run(control, "window", str(window()["id"]), action)

        def capture(name):
            run("grim", "-l", "1", "-o", OUTPUT, artifacts / (name + ".png"))

        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def move(x, y):
            pointer.send(f"move {x} {y} {WIDTH} {HEIGHT}")

        trace = artifacts / "files-wayland.log"
        files = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "files"],
                                            dict(env, MAINLINE_SHELL_SIZE="790x560", WAYLAND_DEBUG="client"),
                                            trace))
        wait_for(window, "native Files mapped", files)
        time.sleep(.28)

        def hover(rect, h, v):
            x = rect["x"] + (3 if h < 0 else rect["width"] - 3 if h else rect["width"] // 2)
            y = rect["y"] + (3 if v < 0 else rect["height"] - 3 if v else rect["height"] // 2)
            move(x, y)
            return x, y

        def cursor_attachment(text):
            matches = list(re.finditer(CURSOR, text))
            if not matches:
                return None
            event = matches[-1]
            attachments = re.findall(re.escape(event[1]) + r"\.attach\((wl_buffer[#@][0-9]+),",
                                     text[:event.start()])
            return attachments[-1] if attachments else None

        def traffic(offset):
            with trace.open("rb") as stream:
                stream.seek(offset)
                return stream.read().decode("utf-8", errors="replace")

        def begin_resize(offset, name):
            pointer.send("press")

            def accepted():
                text = traffic(offset)
                request = re.search(REQUEST, text)
                return request if request and re.search(r"xdg_toplevel[#@][0-9]+\.configure\(",
                                                       text[request.end():]) else None
            return wait_for(accepted, f"{name} resize configure", files)

        for name, h, v, expected_edge in (
                ("top", 0, -1, 1), ("bottom", 0, 1, 2), ("left", -1, 0, 4), ("right", 1, 0, 8),
                ("top-left", -1, -1, 5), ("top-right", 1, -1, 9),
                ("bottom-left", -1, 1, 6), ("bottom-right", 1, 1, 10)):
            before = window()["rect"]
            move(before["x"] + before["width"] // 2, before["y"] + before["height"] // 2)
            time.sleep(.04)
            offset = trace.stat().st_size
            x, y = hover(before, h, v)
            cursor = wait_for(lambda: cursor_attachment(traffic(offset)), f"{name} cursor", files)
            sent = begin_resize(offset, name)

            def geometry(delta):
                return {"x": before["x"] - (delta if h < 0 else 0),
                        "y": before["y"] - (delta if v < 0 else 0),
                        "width": before["width"] + delta * abs(h),
                        "height": before["height"] + delta * abs(v)}

            def near(expected):
                current = window()["rect"]
                return current if all(abs(current[key] - size) <= 1 for key, size in expected.items()) else None

            move(x + 24 * h, y + 24 * v)
            intermediate = wait_for(lambda: near(geometry(24)), f"{name} pressed resize midpoint", files)
            move(x + 51 * h, y + 51 * v)
            after = wait_for(lambda: near(geometry(51)), f"{name} pressed resize final size", files)
            pointer.send("release")
            text = traffic(offset)
            press = re.search(BUTTON, text)
            assert press and sent[1] == press[1] and int(sent[2]) == expected_edge, (name, sent, press)
            result[name] = {"before": before, "intermediate": intermediate, "after": after,
                            "edge": expected_edge, "press_serial": int(press[1]),
                            "cursor_buffer": cursor}
            capture(name)
        assert len({row["cursor_buffer"] for row in result.values()}) >= 4, result

        floating_size = (window()["rect"]["width"], window()["rect"]["height"])
        for action, flag, value, size in (("snap-left", "snap", "left", (WIDTH // 2, HEIGHT)),
                                          ("maximize", "maximized", True, (WIDTH, HEIGHT)),
                                          ("fullscreen", "fullscreen", True, (WIDTH, HEIGHT))):
            def at_size(width, height):
                row = window()
                return row if row and (row["rect"]["width"], row["rect"]["height"]) == (width, height) else None

            manage(action)
            placed = wait_for(lambda: row if (row := at_size(*size)) and row[flag] == value else None, action, files)
            offset = trace.stat().st_size
            x, y = hover(placed["rect"], 1, 0)
            pointer.send("press")
            move(max(0, x - 46), y)
            pointer.send("release")
            time.sleep(.09)
            assert not re.search(REQUEST, traffic(offset)), action
            assert window()["rect"] == placed["rect"], action
            if action == "snap-left":
                manage("unsnap")
            else:
                manage(action)
            wait_for(lambda: row if (row := at_size(*floating_size)) and not row[flag] else None, f"left {action}", files)

        floating = window()["rect"]
        offset = trace.stat().st_size
        move(floating["x"] + 200, floating["y"] + floating["height"] // 2)
        pointer.send("press")
        move(floating["x"] + 240, floating["y"] + floating["height"] // 2)
        pointer.send("release")
        assert window()["rect"] == floating
        assert not re.search(REQUEST, traffic(offset))

        # Shrinking an anchored corner must stop at the hints from this client.
        limits = re.findall(r"xdg_toplevel[#@][0-9]+\.set_min_size\(([0-9]+), ([0-9]+)\)", trace.read_text())
        min_w, min_h = map(int, limits[-1])
        x, y = hover(floating, -1, -1)
        begin_resize(trace.stat().st_size, "minimum")
        move(x + floating["width"] - min_w + 80, y + floating["height"] - min_h + 80)
        bounded = {"x": floating["x"] + floating["width"] - min_w,
                   "y": floating["y"] + floating["height"] - min_h, "width": min_w, "height": min_h}
        wait_for(lambda: window()["rect"] == bounded, "resize constrained by XDG minimum", files)
        pointer.send("release")
        capture("minimum")
        result["minimum"] = bounded
        result["placement_protected"] = ["snap", "maximize", "fullscreen"]
        result["content_drag_protected"] = True
    (artifacts / "results.json").write_text(json.dumps(result, indent=2) + "\n")
    print("PASS eight Wayland resize handles, cursor changes, matching input serial, placement guards and minimum limits")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve())
