#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Keep an unacked CSD buffer on its original output while restoring placement."""
import argparse
from contextlib import ExitStack
from io import BytesIO
import json
import os
from pathlib import Path
import signal
import subprocess
import time

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import wait_for


CENTER, RIGHT = "HEADLESS-2", "HEADLESS-1"
FILES = "org.dodaskot.MainlineShell.Files"
FULL = {"x": 0, "y": 0, "width": 2560, "height": 1440}
MAXIMIZED = dict(FULL, y=42, height=1440 - 42 - 94)  # top bar 38 floating 4 below the edge, floating dock 84 + 10
SNAPPED_RIGHT = dict(MAXIMIZED, x=1280, width=1280)
PORTRAIT = {"x": 2560, "y": 0, "width": 864, "height": 1536}
PORTRAIT_MAXIMIZED = dict(PORTRAIT, y=42, height=1536 - 42 - 94)


def exercise(stage, artifacts):
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    (config / "settings.json").write_text('{"theme":"daylight","language":0,"animation":5,"glass_motion":false}')
    (config / "desktop.json").write_text('{"panel_defaults":{"height":38,"dock_mode":"always"}}')
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_GPU="0", WLR_HEADLESS_OUTPUTS="2",
               GDK_BACKEND="wayland", GTK_USE_PORTAL="0")
    result = {}
    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test", "--",
                                              lib / "native-session-start"], env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland", server)

        def run(*cmd):
            return subprocess.check_output(cmd, env=env, timeout=5)

        run("wlr-randr", "--output", CENTER, "--custom-mode", "2560x1440@60Hz", "--pos", "0,0",
            "--output", RIGHT, "--custom-mode", "1920x1080@60Hz", "--scale", "1.25", "--transform", "90",
            "--pos", "2560,0")
        control = lib / "mainline-desktop-control"
        run(control, "focus-output", CENTER)

        def window():
            state = json.loads(run(control, "state"))
            return next((entry for entry in state["windows"] if entry["app"] == FILES), None)

        def manage(*action):
            run(control, "window", str(window()["id"]), *action)

        def capture(output, name):
            payload = run("grim", "-s", "1", "-l", "1", "-o", output, "-")
            (artifacts / (name + ".png")).write_bytes(payload)
            with Image.open(BytesIO(payload)) as frame:
                return frame.convert("RGB")

        files = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "files"],
                                            dict(env, MAINLINE_SHELL_SIZE="790x560", WAYLAND_DEBUG="client"),
                                            artifacts / "files-wayland.log"))

        def matches(row, flags):
            return row and all(row[name] == value for name, value in flags.items())

        def expect(rect, **flags):
            return wait_for(lambda: row if (row := window()) and row["rect"] == rect
                            and matches(row, flags) else None, f"{rect}, {flags}", files)

        def mapped():
            row = window()
            return row if row and row["rect"]["width"] == 790 and row["output"] == CENTER else None

        def paused_restore(name, action, target, **flags):
            old = window()
            neighbor = capture(RIGHT, name + "-neighbor-before")
            assert neighbor.size == (864, 1536)
            files.send_signal(signal.SIGSTOP)
            try:
                status = Path(f"/proc/{files.pid}/status")
                wait_for(lambda: status.read_text().split("State:", 1)[1].strip().startswith("T"),
                         "own GUI client stopped before configure", server)
                manage(action)
                pending = wait_for(lambda: row if matches(row := window(), flags) else None,
                                   f"{name} state toggled while client stopped", server)
                time.sleep(.16)
                waiting = capture(RIGHT, name + "-neighbor-pending")
                body = (0, 100, neighbor.width, neighbor.height - 100)
                difference = ImageChops.difference(neighbor.crop(body), waiting.crop(body))
                # Fractional-scale sampling and the animated wallpaper rim can
                # produce a few RGB steps while the adjacent content stays put.
                leaked = difference.point(lambda value: value if value > 8 else 0).getbbox()
                result[name] = {"before": old, "pending": pending, "neighbor_diff_bbox": leaked,
                                "max_neighbor_channel_drift": max(high for _, high in difference.getextrema())}
                (artifacts / "results.json").write_text(json.dumps(result, indent=2) + "\n")
                assert pending["rect"] == old["rect"], (name, old["rect"], pending["rect"])
                assert not leaked, (name, leaked)
            finally:
                files.send_signal(signal.SIGCONT)
            result[name]["committed"] = expect(target, **flags)
            capture(CENTER, name + "-committed")
            (artifacts / "results.json").write_text(json.dumps(result, indent=2) + "\n")

        original = wait_for(mapped, "CSD Files mapped on QHD", files)
        assert original["pid"] == files.pid
        # Wait for the real panels to reserve their space before recording
        # the floating position, which may move when those layers first map.
        manage("maximize")
        expect(MAXIMIZED, maximized=True)
        manage("maximize")
        floating = wait_for(lambda: row if (row := mapped()) and not row["maximized"] else None,
                            "floating window after both panels mapped", files)["rect"]

        manage("maximize")
        expect(MAXIMIZED, maximized=True)
        paused_restore("maximize-to-floating", "maximize", floating, maximized=False, fullscreen=False)

        manage("fullscreen")
        expect(FULL, fullscreen=True)
        paused_restore("fullscreen-to-floating", "fullscreen", floating, maximized=False, fullscreen=False)

        manage("maximize")
        expect(MAXIMIZED, maximized=True)
        manage("fullscreen")
        expect(FULL, maximized=True, fullscreen=True)
        paused_restore("fullscreen-to-maximize", "fullscreen", MAXIMIZED, maximized=True, fullscreen=False)
        manage("maximize")
        expect(floating, maximized=False, fullscreen=False)

        manage("snap-right")
        expect(SNAPPED_RIGHT, snap="right")
        manage("fullscreen")
        expect(FULL, snap="right", fullscreen=True)
        paused_restore("fullscreen-to-right-snap", "fullscreen", SNAPPED_RIGHT, snap="right", fullscreen=False)
        manage("unsnap")
        expect(floating, snap="", fullscreen=False)

        def transfer_roundtrip(name, center, portrait, **flags):
            before = expect(center, output=CENTER, focused=True, **flags)
            manage("move", RIGHT)
            across = expect(portrait, output=RIGHT, focused=True, **flags)
            capture(RIGHT, f"{name}-portrait")
            manage("move", CENTER)
            returned = expect(center, output=CENTER, focused=True, **flags)
            assert before["id"] == across["id"] == returned["id"] and returned["pid"] == files.pid
            result[name] = {"before": before, "portrait": across, "returned": returned}

        manage("snap-right")
        expect(SNAPPED_RIGHT, snap="right")
        manage("fullscreen")
        transfer_roundtrip("snap-fullscreen-transfer", FULL, PORTRAIT, snap="right", fullscreen=True)
        manage("fullscreen")
        expect(SNAPPED_RIGHT, snap="right", fullscreen=False)
        manage("unsnap")
        result["snap-fullscreen-transfer"]["floating"] = expect(floating, snap="", fullscreen=False)
        capture(CENTER, "snap-fullscreen-transfer-floating")

        manage("maximize")
        transfer_roundtrip("maximize-transfer", MAXIMIZED, PORTRAIT_MAXIMIZED, maximized=True)
        manage("maximize")
        result["maximize-transfer"]["floating"] = expect(floating, maximized=False)
        capture(CENTER, "maximize-transfer-floating")

        # A restore completed on the narrower display still fits its workarea.
        max_offset = PORTRAIT["width"] - floating["width"]
        assert 0 < max_offset < floating["x"]
        manage("fullscreen")
        expect(FULL, fullscreen=True)
        manage("move", RIGHT)
        expect(PORTRAIT, output=RIGHT, fullscreen=True)
        manage("fullscreen")
        result["restore-on-portrait"] = expect(dict(floating, x=PORTRAIT["x"] + max_offset),
                                                output=RIGHT, fullscreen=False, focused=True)
        capture(RIGHT, "restore-on-portrait")
        (artifacts / "results.json").write_text(json.dumps(result, indent=2) + "\n")
    print("PASS CSD restore loops and mixed-DPI transfers preserve the floating anchor and adjacent output")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve())
