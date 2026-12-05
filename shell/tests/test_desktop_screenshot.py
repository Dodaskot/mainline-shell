#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify that the focused-display shortcut captures in-process without granting external capture access."""
import argparse
import os
from pathlib import Path
import stat
import subprocess
import tempfile

from PIL import Image

from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import ROOT, wait_for


def exercise(artifacts, compositor):
    with tempfile.TemporaryDirectory(prefix="mainline-shot-") as directory:
        runtime = Path(directory)
        env = dict(os.environ, HOME=directory, XDG_RUNTIME_DIR=directory, XDG_CONFIG_HOME=directory,
                   WLR_HEADLESS_OUTPUTS="2", MAINLINE_TEST_RESTRICT_SCREENSHOT="1")
        for key in ("SWAYSOCK", "DISPLAY", "WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DBUS_SESSION_BUS_ADDRESS"):
            env.pop(key, None)
        with process([compositor, "--headless-test"], env, artifacts / "compositor.log") as server:
            env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                            if path.is_socket()), None), "Wayland socket", server)
            denied = subprocess.run(["grim", "-"], env=env, capture_output=True, timeout=4)
            assert denied.returncode and not denied.stdout
            control = compositor.with_name("mainline-desktop-control")
            subprocess.run([control, "focus-output", "HEADLESS-2"], env=env, check=True, timeout=3)
            subprocess.run(["wlr-randr", "--output", "HEADLESS-2", "--custom-mode", "900x640@60Hz"],
                           env=env, check=True, timeout=3)
            keyboard = build_input(runtime)
            pressed = subprocess.run([keyboard], env=env, input="m 64 0\nk 99 1\nk 99 0\nm 0 0\n",
                                     capture_output=True, text=True, timeout=3, check=True)
            assert pressed.stdout.count("ok") == 4
            image = wait_for(lambda: next(runtime.glob("mainline-screenshot-HEADLESS-2-*.png"), None),
                             "native shortcut screenshot", server)
            assert stat.S_IMODE(image.stat().st_mode) == 0o600
            with Image.open(image) as result:
                assert result.size == (900, 640), result.size
                result.save(artifacts / "focused-output.png")
            denied = subprocess.run(["grim", "-"], env=env, capture_output=True, timeout=4)
            assert denied.returncode and not denied.stdout
            print("PASS external capture denied, Super+Print saved only the focused display with mode 0600")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--compositor", type=Path, default=ROOT / "compositor/mainline-compositor")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.artifacts, args.compositor.resolve())
