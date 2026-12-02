#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise imported directional focus in a private three-output Wayland seat."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import select
import subprocess
import sys
import time

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import GTK_CLIENT, LOGO, NativeImporter, apply_native, build_input
from test_sway_session import ROOT, wait_for


LEFT, CENTER, RIGHT = "HEADLESS-3", "HEADLESS-2", "HEADLESS-1"


def exercise(compositor, artifacts):
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    control = compositor.with_name("mainline-desktop-control")
    env = dict(os.environ, GDK_BACKEND="wayland", WLR_HEADLESS_OUTPUTS="3", GTK_USE_PORTAL="0", NO_AT_BRIDGE="1",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    with ExitStack() as stack:
        server = stack.enter_context(process([compositor, "--headless-test"], env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland socket", server)
        os.environ["WAYLAND_DISPLAY"] = env["WAYLAND_DISPLAY"]

        def run(*args):
            return subprocess.check_output(args, env=env, timeout=4)

        run("wlr-randr", "--output", LEFT, "--custom-mode", "1920x1080@60Hz", "--transform", "270", "--pos", "0,0",
            "--output", CENTER, "--custom-mode", "2560x1440@60Hz", "--pos", "1080,240",
            "--output", RIGHT, "--custom-mode", "1920x1080@60Hz", "--transform", "90", "--pos", "3640,0")
        config = runtime / "focus.conf"
        # Deliberately generated fixture. The test only applies these typed, non-exec commands.
        config.write_text("set $mod Mod4\nbindsym $mod+Left focus left\nbindsym $mod+Right focus right\n")
        profile = NativeImporter().import_files((("sway", config),))
        assert not profile.diagnostics and len(profile.final) == 2, profile.diagnostics
        apply_native(control, profile)

        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ready"

        def key(code, mods=0, group=0):
            for command in (f"m {mods} {group}", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ok"

        def state():
            return json.loads(run(control, "state"))

        def focus():
            snapshot = state()
            title = next((window["title"] for window in snapshot["windows"] if window["focused"]), None)
            output = next((output["name"] for output in snapshot["outputs"] if output["focused"]), None)
            return title, output

        def window(title):
            return next((entry for entry in state()["windows"] if entry["title"] == title), None)

        def action(title, name):
            run(control, "window", str(window(title)["id"]), name)

        def launch(title, output):
            run(control, "focus-output", output)
            keys = artifacts / f"{title}.keys"
            keys.write_text("")
            stack.enter_context(process([sys.executable, "-B", "-c", GTK_CLIENT, title, keys],
                                        env, artifacts / f"{title}.log"))
            wait_for(lambda: focus() == (title, output), f"{title} focused on {output}", server)
            return keys

        def capture(output, name):
            run("grim", "-o", output, artifacts / f"{name}.png")

        left_keys = launch("Left", LEFT)
        middle_keys = launch("Middle left", CENTER)
        launch("Middle right", CENTER)
        launch("Right", RIGHT)
        action("Middle left", "snap-left")
        action("Middle right", "snap-right")
        action("Middle right", "focus")
        assert focus() == ("Middle right", CENTER)
        layout = state()["outputs"]

        key(105, LOGO)  # Left stays local if a window is in that direction.
        assert focus() == ("Middle left", CENTER)
        capture(CENTER, "01-local-left")
        key(105, LOGO)
        crossed_left = focus()
        key(30)  # A must reach the client on the newly focused output.
        wait_for(lambda: left_keys.stat().st_size or middle_keys.stat().st_size,
                 "letter input in either destination or source client", server)
        received_left = left_keys.read_text().splitlines() == ["38"]
        capture(LEFT, "02-crossed-left")
        action("Left", "focus")
        key(105, LOGO)
        edge = focus()

        key(106, LOGO, group=1)  # Directional symbols work in the Ukrainian XKB group too.
        crossed_right_to_center = focus()
        action("Middle left", "focus")
        key(106, LOGO)
        assert focus() == ("Middle right", CENTER)
        key(106, LOGO)
        crossed_right = focus()
        capture(RIGHT, "03-crossed-right")

        run(control, "move-workspace", str(window("Right")["id"]), "2")
        action("Middle right", "focus")
        key(106, LOGO)
        entered_empty = focus()
        key(46)  # C must never reach Middle right after choosing the empty right output.
        time.sleep(.15)
        empty_leaked_previous = "54" in (artifacts / "Middle right.keys").read_text().splitlines()
        key(105, LOGO)
        returned_from_empty = focus()

        checks = {"left_across_outputs": crossed_left == ("Left", LEFT), "delivered_key_to_left": received_left,
                  "no_output_wrapping": edge == ("Left", LEFT),
                  "right_from_ukrainian_group": crossed_right_to_center == ("Middle left", CENTER),
                  "right_across_outputs": crossed_right == ("Right", RIGHT), "empty_workspace_focused": entered_empty == (None, RIGHT),
                  "empty_workspace_did_not_send_key_to_old_window": not empty_leaked_previous,
                  "left_from_empty_workspace": returned_from_empty == ("Middle right", CENTER)}
        receipt = {"checks": checks, "outputs": layout, "focused_after_left": crossed_left,
                   "focused_after_right": crossed_right, "focused_on_empty": entered_empty,
                   "focused_leaving_empty": returned_from_empty, "old_center_keys": middle_keys.read_text().splitlines()}
        (artifacts / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
        assert all(checks.values()), checks
        print("PASS imported directional focus, local priority, another output, EN/UA, empty-workspace routing")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compositor", type=Path, default=ROOT / "compositor/mainline-compositor")
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.compositor.resolve(), args.artifacts.resolve())
