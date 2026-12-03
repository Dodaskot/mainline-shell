#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Measure the close transition when a Wayland or Xwayland app exits on its own."""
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
from test_window_transitions import record


APP = "org.mainline.ClientClose"
TITLE = "Client close fixture"
MOTION_MS = 420
X11_FIXTURE = """
import gi
from pathlib import Path
import sys

gi.require_version("Gtk", "3.0")
from gi.repository import GLib, Gtk

def draw(_widget, context):
    context.set_source_rgb(101 / 255, 194 / 255, 220 / 255)
    context.paint()

def poll():
    if not Path(sys.argv[2]).exists():
        return GLib.SOURCE_CONTINUE
    window.destroy()
    Gtk.main_quit()
    return GLib.SOURCE_REMOVE

window = Gtk.Window(title=sys.argv[1])
window.set_default_size(420, 240)
area = Gtk.DrawingArea()
area.connect("draw", draw)
window.add(area)
window.show_all()
GLib.timeout_add(20, poll)
Gtk.main()
"""


def exercise(artifacts, compositor, animated, xwayland):
    artifacts.mkdir(parents=True)
    frames, errors = [], []
    stop = threading.Event()
    with tempfile.TemporaryDirectory(prefix="mainline-close-") as private, ExitStack() as stack:
        runtime = Path(private)
        config = runtime / "config/mainline-shell"
        config.mkdir(parents=True)
        (config / "desktop.json").write_text(json.dumps({"panel_defaults": {"motion_ms": MOTION_MS}}))
        (config / "settings.json").write_text(json.dumps({"animation": "fade" if animated else "off"}))
        env = dict(os.environ, XDG_RUNTIME_DIR=private, XDG_CONFIG_HOME=str(config.parent),
                   DBUS_SESSION_BUS_ADDRESS=f"unix:path={runtime}/absent", WLR_HEADLESS_OUTPUTS="1",
                   MAINLINE_SHELL_LIBDIR=str(compositor.parent),
                   MAINLINE_SHELL_XWAYLAND="1" if xwayland else "0")
        for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "XAUTHORITY", "MAINLINE_SHELL_SESSION_PROFILE"):
            env.pop(key, None)
        command = [compositor, "--headless-test"]
        if xwayland:
            discovery = runtime / "display"
            command.extend(["--", "sh", "-c", 'printf "%s\\n%s\\n" "$DISPLAY" "$XAUTHORITY" > "$1"; exec sleep 60',
                            "sh", discovery])
        server = stack.enter_context(process(command, env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                       if path.is_socket()), None), "private Wayland", server)
        control = compositor.with_name("mainline-desktop-control")

        def find_window():
            state = json.loads(subprocess.check_output([control, "state"], env=env, timeout=4))
            return next((row for row in state["windows"] if row["title"] == TITLE and row["rect"]["width"] > 0), None)

        quit_flag = runtime / "quit"
        client_env = dict(env, WAYLAND_DEBUG="client")
        if xwayland:
            wait_for(lambda: discovery.exists() and discovery.stat().st_size, "private Xwayland display", server)
            display, authority = discovery.read_text().splitlines()
            assert display and Path(authority).is_file(), "Xwayland did not start in the private session"
            client_env.update(GDK_BACKEND="x11", DISPLAY=display, XAUTHORITY=authority)
            client_command = [sys.executable, "-B", "-c", X11_FIXTURE, TITLE, quit_flag]
        else:
            client_command = ["foot", "-a", APP, "-T", TITLE, "-w", "420x240", "-o", "csd.preferred=server",
                              "-o", "colors-dark.background=65c2dc", "sh", "-c",
                              'while [ ! -e "$1" ]; do sleep .02; done', "sh", quit_flag]
        client = stack.enter_context(process(client_command, client_env, artifacts / "client.log"))
        window = wait_for(find_window, "mapped client", client)
        time.sleep(MOTION_MS / 1000 + .15)
        photographer = threading.Thread(target=record, args=(env, artifacts, frames, stop, errors))
        photographer.start()
        try:
            wait_for(lambda: len(frames) >= 3, "settled client frames", server)
            trigger = time.monotonic()
            quit_flag.touch()
            wait_for(lambda: client.poll() is not None, "application exits on its own", server)
            assert client.returncode == 0
            wait_for(lambda: find_window() is None, "window no longer listed", server)
            gone = time.monotonic()
            time.sleep(MOTION_MS / 1000 + .2)
        finally:
            stop.set()
            photographer.join(5)
        assert not photographer.is_alive() and not errors, errors

    rect = window["rect"]
    sample = (rect["x"] + rect["width"] * 3 // 4, rect["y"] + rect["height"] * 3 // 4)
    trace = []
    for finish, path in frames:
        with Image.open(path) as image:
            blue = image.convert("RGB").getpixel(sample)[2]
        trace.append({"ms": round((finish - trigger) * 1000, 3), "frame": path.name, "blue": blue})
    before, after = trace[0]["blue"], trace[-1]["blue"]
    assert before >= 210 and after <= 10, (before, after)
    faded = [row for row in trace if row["ms"] >= 0 and after + 4 < row["blue"] < before - 4]
    levels = sorted({row["blue"] for row in faded})
    result = {"sample": sample, "before": before, "after": after, "intermediate_levels": levels,
              "window_removed_ms": round((gone - trigger) * 1000, 3), "frames": trace}
    (artifacts / "result.json").write_text(json.dumps(result, indent=2) + "\n")
    assert len(levels) in (range(3, 256) if animated else range(1)), levels
    print(artifacts.name, "client window close intermediate levels", levels)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compositor", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--xwayland", action="store_true", help="use a real GTK X11 window")
    args = parser.parse_args()
    for name, animated in (("animated", True), ("reduced-motion", False)):
        exercise(args.artifacts / name, args.compositor.resolve(), animated, args.xwayland)
