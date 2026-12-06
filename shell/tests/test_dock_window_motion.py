#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify that a Wayland client's visible window shrinks to its actual dock icon."""
import argparse
from contextlib import ExitStack, closing
from io import BytesIO
import json
import os
from pathlib import Path
import subprocess
import time

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


WIDTH, HEIGHT = 1280, 720
IDENTITY = "org.mainline.DockMotion"


def green_bounds(picture):
    red, green, blue = picture.split()
    candidates = ImageChops.darker(ImageChops.subtract(green, red), ImageChops.subtract(green, blue))
    return candidates.point(lambda value: 255 if value > 24 else 0).getbbox()


def exercise(stage, output):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    settings.mkdir(parents=True, mode=0o700)
    (settings / "settings.json").write_text('{"theme":"graphite","language":0,"animation":3}')
    (settings / "desktop.json").write_text('{"panel_defaults":{"motion_ms":420,"dock_mode":"always"}}')
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
               MAINLINE_SHELL_GPU="0", WLR_HEADLESS_OUTPUTS="1", GDK_BACKEND="wayland")
    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"], env,
                                             output / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*") if path.is_socket()), None),
                                          "isolated Wayland display", server)
        stack.enter_context(process([lib / "native-session-start"], env, output / "chrome.log"))
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        Atspi.init()

        def run(*args):
            return subprocess.check_output(args, env=env, timeout=4)

        def window(identity):
            return next((row for row in json.loads(run(lib / "mainline-desktop-control", "state"))["windows"]
                         if row["app"] == identity), None)

        def manage(row, action):
            run(lib / "mainline-desktop-control", "window", str(row["id"]), action)

        for i in range(3):
            app = f"{IDENTITY}{i}"
            stack.enter_context(process(["foot", "-a", app, "-T", app, "-w", "480x320",
                "-o", "main.pad=0x0", "-o", f"colors-dark.background={'15de55' if i == 2 else '2b2838'}",
                "sleep", "60"], env, output / f"foot-{i}.log"))
            wait_for(lambda: window(app), app, server)
        row = window(IDENTITY + "2")
        wait_for(lambda: window(row["app"])["focused"], "front target", server)

        def children(node):
            node.clear_cache()
            return [child for i in range(node.get_child_count()) if (child := node.get_child_at_index(i))]

        def dock_point():
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                for app in children(Atspi.get_desktop(0)):
                    for frame in children(app):
                        if frame.get_name() != "Dock":
                            continue
                        for item in children(frame):
                            if item.get_name() == row["app"]:
                                button = item.get_extents(Atspi.CoordType.WINDOW)
                                dock = frame.get_extents(Atspi.CoordType.WINDOW)
                                if button.width > 0 and dock.width > 0:
                                    return ((WIDTH-dock.width)//2+button.x+button.width//2,
                                            HEIGHT-10-dock.height+button.y+button.height//2)
            except GLib.Error:
                return None

        wait_for(dock_point, "actual running-app dock icon", server)
        time.sleep(.6)  # let the dock finish widening for the three new clients
        anchor = wait_for(dock_point, "settled running-app dock icon", server)
        assert abs(anchor[0]-WIDTH//2) >= 80, anchor

        # Both endpoints are inside this region. Keep PNG encoding and disk
        # writes short enough to follow the picture during its whole flight.
        left, top = WIDTH // 4, HEIGHT // 4
        region = f"{left},{top} {WIDTH // 2}x{HEIGHT - top}"

        def capture(name):
            payload = run("grim", "-l", "0", "-g", region, "-")
            with Image.open(BytesIO(payload)) as image:
                bounds = green_bounds(image.convert("RGB"))
            (output / f"{name}.png").write_bytes(payload)
            if bounds:
                x0, y0, x1, y1 = bounds
                return (x0 + left, y0 + top, x1 + left, y1 + top)

        initial = wait_for(lambda: capture("before"), "green app's foreground surface", server)
        def width(box):
            return box[2]-box[0]

        def center(box):
            return (box[0]+box[2])/2, (box[1]+box[3])/2

        time.sleep(.5)
        manage(row, "minimize")
        toward = []
        for index in range(15):
            bounds = capture(f"minimize-{index:02}")
            if bounds:
                toward.append(bounds)
        wait_for(lambda: capture("minimized") is None, "minimized pixels have left the output", server)
        assert window(row["app"])["hidden"]
        closer = [box for box in toward if width(box) < width(initial)*.6]
        assert closer and abs(center(closer[-1])[0]-anchor[0]) < 65 and center(closer[-1])[1] > center(initial)[1]+100, (
            anchor, initial, toward)
        assert any(width(box) < .85*width(initial) and box[3]-box[1] > .45*width(box) for box in toward), toward

        restored_from = wait_for(dock_point, "dock icon of the minimized app", server)
        pointer.send(f"move {restored_from[0]} {restored_from[1]} {WIDTH} {HEIGHT}")
        pointer.send("press")
        pointer.send("release")
        from_dock = [bounds for index in range(15) if (bounds := capture(f"restore-{index:02}"))]
        assert any(width(bounds) < .7*width(initial) for bounds in from_dock), (
            anchor, restored_from, window(row["app"]), from_dock)
        wait_for(lambda: capture("restored") == initial and window(row["app"])["focused"], "actual dock click restored the window", server)

        manage(row, "minimize")
        time.sleep(.15)
        before_reverse = capture("before-reversal")
        manage(row, "focus")
        reversal = [bounds for index in range(15) if (bounds := capture(f"reversal-{index:02}"))]
        assert before_reverse and any(width(bounds) < width(before_reverse)-6 for bounds in reversal), (before_reverse, reversal)
        wait_for(lambda: capture("restored-after-reversal") == initial, "reversal restored the exact original geometry", server)
        results = {"anchor": anchor, "initial": initial, "minimizing": toward, "restoring": from_dock,
                   "before_reversal": before_reverse, "after_reversal": reversal}
        (output / "receipt.json").write_text(json.dumps(results, indent=2) + "\n")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve())
