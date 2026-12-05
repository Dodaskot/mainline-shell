#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify native output transactions and pixel-exact screenshot capture."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

from PIL import Image, ImageChops

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "shell"))
from display_settings import parse_output_heads
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import wait_for

CLIENT = """
import gi
gi.require_version("Gtk","3.0")
from gi.repository import Gtk
w=Gtk.Window(title="Static capture reference")
w.set_default_size(360,240)
area=Gtk.DrawingArea()
def draw(a,c):
    x,y=a.get_allocated_width(),a.get_allocated_height()
    for px,py,r,g,b in [(0,0,1,0,0),(.5,0,0,1,0),(0,.5,0,0,1),(.5,.5,.75,.3,.2)]:
        c.set_source_rgb(r,g,b)
        c.rectangle(px*x,py*y,x/2,y/2)
        c.fill()
    return False
area.connect("draw",draw)
w.add(area)
w.show_all()
w.fullscreen()
Gtk.main()
"""


def exercise(artifacts, renderer):
    with tempfile.TemporaryDirectory(prefix="ml-output-") as name:
        runtime = Path(name)
        env = dict(os.environ, HOME=name, XDG_RUNTIME_DIR=name, XDG_CONFIG_HOME=name,
                   XDG_CACHE_HOME=name, XDG_DATA_HOME=name, WLR_HEADLESS_OUTPUTS="2", WLR_RENDERER=renderer,
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={name}/no-system-bus", GDK_BACKEND="wayland",
                   GTK_USE_PORTAL="0", NO_AT_BRIDGE="1", GIO_USE_VFS="local")
        for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK", "DBUS_SESSION_BUS_ADDRESS",
                    "AT_SPI_BUS_ADDRESS", "MAINLINE_TEST_RESTRICT_SCREENSHOT"):
            env.pop(key, None)
        with process(["dbus-daemon", "--session", "--nofork", f"--address=unix:path={runtime}/bus"],
                     env, artifacts / "bus.log") as bus:
            wait_for((runtime / "bus").is_socket, "private bus", bus)
            env["DBUS_SESSION_BUS_ADDRESS"] = f"unix:path={runtime}/bus"
            with process([ROOT / "compositor/mainline-compositor", "--headless-test"],
                         env, artifacts / "compositor.log") as server:
                env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                                                  "Wayland socket", server)
                helper = ROOT / "ui/mainline-shell-output-modes"
                ctl = ROOT / "compositor/mainline-desktop-control"

                def run(*args, check=True, **kwargs):
                    return subprocess.run(args, env=env, check=check, timeout=5, **kwargs)

                def output(*args, check=True):
                    return run(helper, *args, check=check, capture_output=True, text=True)

                def heads():
                    return {o["name"]: o for o in parse_output_heads(output("--list").stdout)}

                before = heads()
                assert len(before) == 2, before
                output("--apply", "--output", "HEADLESS-1", "--scale", "1.5", "--position", "0", "0",
                       "--output", "HEADLESS-2", "--scale", "2", "--position", "1400", "0", "--transform", "1")
                after = heads()
                assert after["HEADLESS-1"]["scale"] == 1.5
                assert after["HEADLESS-2"]["scale"] == 2 and after["HEADLESS-2"]["rect"]["x"] == 1400
                assert after["HEADLESS-2"]["rect"]["height"] == after["HEADLESS-2"]["current_mode"]["width"] // 2
                for invalid in [("--output", "NO-SUCH-HEAD", "--scale", "1"),
                                ("--output", "HEADLESS-2", "--mode", "9999", "9999", "60000")]:
                    rejected = output("--apply", "--output", "HEADLESS-1", "--scale", "2", *invalid, check=False)
                    assert rejected.returncode and heads() == after
                output("--set-scale", "HEADLESS-1", "2")
                last = heads()
                assert last["HEADLESS-1"]["scale"] == 2 and last["HEADLESS-2"] == after["HEADLESS-2"]
                (artifacts / "state.json").write_text(json.dumps({"before":before,"after":after,"final":last}, indent=2))
                print("PASS atomic multi-output layout/scale/rotation, invalid transaction rollback, output isolation", flush=True)

                # Only test fixtures use wlr-randr/GTK/grim. Headless output has no
                # advertised physical modes, so supply a custom resolution here.
                run("wlr-randr", "--output", "HEADLESS-2", "--custom-mode", "900x600@60Hz")
                run(ctl, "focus-output", "HEADLESS-2")
                keyboard = build_input(runtime)
                with process([sys.executable, "-B", "-c", CLIENT], env, artifacts / "client.log") as app:
                    def fullscreen():
                        state = json.loads(run(ctl, "state", capture_output=True).stdout)
                        return any(w["title"] == "Static capture reference" and w["fullscreen"] for w in state["windows"])
                    wait_for(fullscreen, "test window fullscreen", app)
                    for scale, tr in [(1.5, 0), (2, 1)]:
                        output("--apply", "--output", "HEADLESS-2", "--scale", str(scale), "--transform", str(tr))
                        run(ctl, "focus-output", "HEADLESS-2")
                        time.sleep(.8)
                        ref = artifacts / f"{scale}x-before.png"
                        actual = artifacts / f"{scale}x-after.png"
                        run("grim", "-o", "HEADLESS-2", "-s", str(scale), ref)
                        run(keyboard, input="m 64 0\nk 99 1\nk 99 0\nm 0 0\n", text=True, capture_output=True)
                        shot = wait_for(lambda: next(runtime.glob("mainline-screenshot-HEADLESS-2-*.png"), None),
                                        "native screenshot", server)
                        shutil.copyfile(shot, actual)
                        shot.unlink()
                        with Image.open(ref) as a, Image.open(actual) as b:
                            a, b = a.convert("RGB"), b.convert("RGB")
                            assert a.size == b.size, (a.size, b.size)
                            assert len(a.getcolors(100) or []) >= 4
                            diff = ImageChops.difference(a, b)
                            pixels = diff.get_flattened_data() if hasattr(diff, "get_flattened_data") else diff.getdata()
                            changed = sum(p != (0,0,0) for p in pixels)
                            print(f"{scale}x transform {tr}: {a.size}, {changed}/{a.width*a.height} changed RGB pixels", flush=True)
                            assert changed == 0, "Native PNG differs from independent reference"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--renderer", default="pixman", choices=["pixman","gles2"])
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.artifacts, args.renderer)
