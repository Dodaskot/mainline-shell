#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Send power-key events through Wayland and observe the actual session lock."""

import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import re
import subprocess
import time

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import wait_for


KEY_POWER = 116


def exercise(stage, artifacts):
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    lib = stage / "lib/mainline-shell"
    keyboard_bin = build_input(runtime)
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell/settings.json"
    settings.parent.mkdir(parents=True, mode=0o700)
    settings.write_text('{"language":1,"theme":"aurora"}\n')
    fixture_bin = runtime / "bin"
    fixture_bin.mkdir()
    generic_locker = fixture_bin / "mainline-shell"
    generic_locker.write_text('#!/bin/sh\n: > "$XDG_RUNTIME_DIR/generic-shell-called"\nexit 127\n')
    generic_locker.chmod(0o700)
    env = dict(os.environ, PATH=f"{fixture_bin}:{os.environ['PATH']}",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", GTK_USE_PORTAL="0",
               MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_SESSION_PROFILE="mobile",
               MAINLINE_SHELL_MOBILE_POWER_BUTTON_LOCK="1", MAINLINE_SHELL_ANDROID_PREVIEW="0",
               GDK_BACKEND="wayland", NO_AT_BRIDGE="1", WLR_HEADLESS_OUTPUTS="1",
               WLR_RENDERER="pixman", WLR_LIBINPUT_NO_DEVICES="1")
    # The fixture exercises the compositor policy. Installation of the real
    # logind inhibitor is tested separately by the native mobile launcher.
    env.pop("WAYLAND_SOCKET", None)
    server_log = artifacts / "compositor.log"
    client_log = artifacts / "focused-client.log"

    def run(*arguments):
        return subprocess.check_output(arguments, env=env, timeout=5)

    def windows():
        return json.loads(run(lib / "mainline-desktop-control", "state"))["windows"]

    def capture(name):
        run("grim", artifacts / name)

    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                             dict(env, WAYLAND_DEBUG="client"), server_log))
        socket = wait_for(lambda: next((path for path in runtime.glob("wayland-*") if path.is_socket()), None),
                          "isolated Wayland socket", server)
        env["WAYLAND_DISPLAY"] = socket.name
        run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", "540x960@60Hz")
        client = stack.enter_context(process(["foot", "--title=Power key fixture", "sleep", "25"],
                                             dict(env, WAYLAND_DEBUG="client"), client_log))
        window = wait_for(lambda: next((row for row in windows() if row["title"] == "Power key fixture"), None),
                          "visible mobile client", client)
        capture("before-power.png")

        keyboard = stack.enter_context(subprocess.Popen([keyboard_bin], env=env, text=True,
                                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE))
        stack.callback(keyboard.terminate)
        assert keyboard.stdout.readline().strip() == "ready"

        def power(pressed):
            keyboard.stdin.write(f"k {KEY_POWER} {int(pressed)}\n")
            keyboard.stdin.flush()
            assert keyboard.stdout.readline().strip() == "ok"

        def assert_unlocked():
            assert server.poll() is None
            assert any(row["id"] == window["id"] for row in windows())
            assert "lock_surface" not in server_log.read_text(errors="replace")

        def lock_acknowledged():
            assert not (runtime / "generic-shell-called").exists(), "Used the generic Mainline Shell launcher"
            return re.search(r"ext_session_lock_v1[#@]\d+\.locked\(", server_log.read_text(errors="replace"))

        power(True)
        time.sleep(.8)
        assert_unlocked()
        power(False)
        time.sleep(.15)
        assert_unlocked()

        power(True)
        assert_unlocked()
        time.sleep(.07)
        power(False)
        wait_for(lock_acknowledged, "ext-session-lock acknowledgement", server)
        assert not windows() and server.poll() is None and client.poll() is None
        assert not re.search(r"wl_keyboard[#@]\d+\.key\([^\n]*, 116,", client_log.read_text(errors="replace"))
        capture("locked-after-short-release.png")
        (artifacts / "receipt.json").write_text(json.dumps({
            "compositor_pid": server.pid, "covered_client_id": window["id"],
            "injected_linux_key": KEY_POWER, "long_hold_ms_at_least": 800,
            "long_release_locked": False, "short_press_locked_before_release": False,
            "short_release_acknowledged_ext_session_lock": True,
            "compositor_retained": True, "covered_client_retained": True,
            "power_sent_to_focused_client": False,
        }, indent=2) + "\n")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve())
