#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify that nested Wayland video inhibits its parent display until pause."""
import argparse
from contextlib import ExitStack
import io
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import time

from PIL import Image

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import wait_for


def mpv_command(path, *command):
    with socket.socket(socket.AF_UNIX) as connection:
        connection.settimeout(4)
        connection.connect(str(path))
        with connection.makefile("rwb") as stream:
            stream.write(json.dumps({"command": command, "request_id": 1}).encode() + b"\n")
            stream.flush()
            for line in stream:
                reply = json.loads(line)
                if reply.get("request_id") == 1:
                    return reply
    raise RuntimeError(f"No reply for {command}")


def exercise(stage, out):
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    nested_runtime = runtime / "nested"
    nested_runtime.mkdir(mode=0o700)
    sample = out / "video.mp4"
    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=480x272:rate=24",
                    "-t", "34", "-c:v", "libx264", "-threads", "2", "-y", sample], check=True)
    timeout = 8
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_GPU="0",
               MAINLINE_TEST_IDLE_SECONDS=str(timeout), WLR_RENDERER="pixman")

    def display(directory):
        return next((path for path in directory.glob("wayland-*") if path.is_socket()), None)

    def dark_frame(environment):
        data = subprocess.check_output(["grim", "-s", "1", "-"], env=environment, timeout=5)
        with Image.open(io.BytesIO(data)) as frame:
            black = frame.convert("RGB").getextrema() == ((0, 0), (0, 0), (0, 0))
        return data if black else None

    with ExitStack() as stack:
        parent = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                             env, out / "parent.log"))
        parent_env = dict(env, WAYLAND_DISPLAY=str(wait_for(lambda: display(runtime), "parent display", parent)))
        nested_log = out / "nested-wayland.log"
        nested_env = dict(parent_env, XDG_RUNTIME_DIR=str(nested_runtime),
                          WLR_BACKENDS="wayland", WLR_WL_OUTPUTS="1", WAYLAND_DEBUG="client")
        nested_env.pop("MAINLINE_TEST_IDLE_SECONDS")
        nested = stack.enter_context(process([lib / "mainline-compositor"], nested_env, nested_log))
        video_env = dict(nested_env, WAYLAND_DISPLAY=str(wait_for(lambda: display(nested_runtime),
                                                                 "nested display", nested)))
        ipc = nested_runtime / "mpv.sock"
        player = stack.enter_context(process(["mpv", "--no-config", "--ao=null", "--vo=wlshm",
                                              "--stop-screensaver=yes", f"--input-ipc-server={ipc}", str(sample)],
                                             video_env, out / "video.log"))
        wait_for(ipc.is_socket, "video control socket", player)

        def parent_request():
            return re.search(r"-> zwp_idle_inhibit_manager_v1#\d+\.create_inhibitor\(new id "
                             r"zwp_idle_inhibitor_v1#(\d+), wl_surface#\d+\)", nested_log.read_text())

        inhibitor = wait_for(parent_request, "nested compositor inhibits its parent output", nested)
        start = time.monotonic()
        while time.monotonic() - start <= 2 * timeout + .5:
            assert player.poll() is None and nested.poll() is None and parent.poll() is None
            assert dark_frame(parent_env) is None, "the parent blanked despite visible video"
            time.sleep(.5)
        elapsed = time.monotonic() - start
        position = mpv_command(ipc, "get_property", "time-pos")["data"]
        assert position >= 2 * timeout, position
        assert mpv_command(ipc, "set_property", "pause", True)["error"] == "success"
        proxy = inhibitor.group(1)
        wait_for(lambda: f"-> zwp_idle_inhibitor_v1#{proxy}.destroy()" in nested_log.read_text(),
                 "pause releases the parent request", nested)
        black = wait_for(lambda: dark_frame(parent_env), "the parent blanks after pause", parent, timeout=timeout+8)
        (out / "parent-idle-after-pause.png").write_bytes(black)
        assert player.poll() is None and nested.poll() is None
    return {"parent_idle_timeout_s": timeout, "unblanked_after_s": elapsed, "video_position_s": position,
            "parent_inhibitor_released": True, "parent_blanked_after_pause": True,
            "client": "mpv with decoded frames", "backends": "headless Wayland parent, nested Wayland, Pixman"}


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    receipt = exercise(args.stage.resolve(), args.artifacts.resolve())
    (args.artifacts / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps(receipt))
