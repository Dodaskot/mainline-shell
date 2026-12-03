#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Require visible and interactive CPU glass while a private GPU helper starts."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


OUTPUT = "HEADLESS-1"
WIDTH, HEIGHT = 540, 960
# Exclude the clock, system tray and navigation from the pixel comparisons.
CONTENT = (12, 100, WIDTH - 12, HEIGHT - 90)
HELPER = """\
import json
import os
from pathlib import Path
import sys
import time

args = sys.argv[1:]
assert args == ["--serve", "3", "4"], args
for fd in args[1:]:
    os.fstat(int(fd))
gate = Path(os.environ["MAINLINE_TEST_GPU_GATE"])
record = gate / "helper.json"
record.with_suffix(".tmp").write_text(json.dumps({"pid": os.getpid(), "args": args}))
record.with_suffix(".tmp").rename(record)
while not (gate / "release").exists():
    time.sleep(.02)
# Close the protocol socket without a hello. No GPU device is needed.
"""


def exercise(stage, out, expect_legacy_block):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    gate = runtime / "gpu-gate"
    gate.mkdir()
    helper = gate / "helper"
    helper.write_text(f"#!{sys.executable}\n" + HELPER)
    helper.chmod(0o700)
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell/settings.json"
    settings.parent.mkdir(parents=True)
    settings.write_text(json.dumps({
        "language": 0, "theme": "aurora", "effects": 2, "glass_gpu": True,
    }))
    env = dict(os.environ, XDG_CURRENT_DESKTOP="Mainline", LC_ALL="C", LANGUAGE="en",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system",
               WLR_RENDERER="pixman", WLR_HEADLESS_OUTPUTS="1", WLR_LIBINPUT_NO_DEVICES="1",
               MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_SESSION_PROFILE="mobile",
               MAINLINE_SHELL_PROFILE="1", MAINLINE_SHELL_GPU=str(helper),
               MAINLINE_TEST_GPU_GATE=str(gate))
    log = out / "shell.log"

    def capture(name):
        path = out / (name + ".png")
        subprocess.run(["grim", "-o", OUTPUT, str(path)], env=env, check=True, timeout=4)
        with Image.open(path) as image:
            assert image.size == (WIDTH, HEIGHT), image.size
            return image.convert("L").crop(CONTENT)

    def difference(before, after):
        return sum(ImageChops.difference(before, after).histogram()[16:]) / (before.width * before.height)

    def submitted_cpu():
        return set(re.findall(r"shell-profile submit frame=(\d+) [^\n]*?helper_us=0\b", log.read_text()))

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, out / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(
            lambda: next((path.name for path in runtime.glob("wayland-*") if path.is_socket()), None),
            "private Wayland display", compositor)
        subprocess.run(["wlr-randr", "--output", OUTPUT, "--custom-mode", f"{WIDTH}x{HEIGHT}@60Hz"],
                       env=env, check=True, timeout=4)
        pointer = VirtualPointer(runtime, env)
        stack.callback(pointer.close)
        blank = capture("00-compositor")
        Atspi.init()
        desktop = Atspi.get_desktop(0)
        started = time.monotonic()
        client = stack.enter_context(process([lib / "mainline-shell", "--shell"], env, log))
        release = gate / "release"
        stack.callback(release.touch)

        def named(parent, role, name):
            try:
                parent.clear_cache()
                for index in range(parent.get_child_count()):
                    child = parent.get_child_at_index(index)
                    if child and child.get_role() == role and child.get_name() == name:
                        return child
            except GLib.Error:
                pass
            return None

        def page(title):
            while GLib.MainContext.default().iteration(False):
                pass
            app = named(desktop, Atspi.Role.APPLICATION, "Mainline Shell")
            return app and named(app, Atspi.Role.FRAME, title)

        waiting = gate / "helper.json"
        wait_for(waiting.exists, "fake GPU helper to enter the hello gate", client)
        helper_state = json.loads(waiting.read_text())
        record = {"helper": helper_state, "legacy_block_expected": expect_legacy_block,
                  "helper_waiting_ms": round((time.monotonic() - started) * 1000)}

        def still_waiting():
            assert client.poll() is None, "shell exited while the GPU hello was pending"
            assert not release.exists(), "GPU hello gate was released"
            pid = helper_state["pid"]
            assert helper.as_posix().encode() in Path(f"/proc/{pid}/cmdline").read_bytes()
            assert "no GPU glass:" not in log.read_text(), "GPU hello already failed"

        def release_helper():
            still_waiting()
            record["release_ms"] = round((time.monotonic() - started) * 1000)
            release.touch()

        if expect_legacy_block:
            # The legacy helper times out after twelve seconds. Observe its
            # startup while the original hello is still outstanding.
            try:
                wait_for(submitted_cpu, "an early CPU frame", client, timeout=2.5)
            except RuntimeError:
                still_waiting()
            else:
                raise AssertionError("The negative-control renderer already presented a CPU frame")
            blocked = capture("01-before-release")
            record["blocked_change"] = difference(blank, blocked)
            assert record["blocked_change"] == 0 and not page("Home"), record
            release_helper()

        def visible_scene(name, previous, min_change):
            pixels = capture(name)
            return pixels if difference(previous, pixels) > min_change else None

        wait_for(lambda: submitted_cpu() and page("Home"), "CPU Home", client, timeout=6)
        home = wait_for(lambda: visible_scene("02-home", blank, .2), "visible CPU Home", client, timeout=3)
        record["home_ms"] = round((time.monotonic() - started) * 1000)
        record["home_change"] = difference(blank, home)
        assert record["home_change"] > .2, record
        if not expect_legacy_block:
            still_waiting()

        def panel_button():
            home_page = page("Home")
            if home_page:
                for role in (Atspi.Role.PUSH_BUTTON, Atspi.Role.TOGGLE_BUTTON, Atspi.Role.PAGE_TAB):
                    button = named(home_page, role, "Panel")
                    if button:
                        return button
            return None

        button = wait_for(panel_button, "Panel button on Home", client, timeout=2)
        box = button.get_extents(Atspi.CoordType.WINDOW)
        x, y = box.x + box.width // 2, box.y + box.height // 2
        assert box.width > 0 and box.height > 0 and 0 <= x < WIDTH and 0 <= y < HEIGHT, box
        frames = submitted_cpu()
        pointer.click(x, y)
        wait_for(lambda: page("Panel") or page("Quick settings"), "Panel after pointer click", client, timeout=3)
        wait_for(lambda: submitted_cpu() - frames, "submitted CPU Panel frame", client, timeout=3)
        panel = wait_for(lambda: visible_scene("03-panel", home, .05), "visible CPU Panel", client, timeout=3)
        record["panel_ms"] = round((time.monotonic() - started) * 1000)
        record["panel_change"] = difference(home, panel)
        assert record["panel_change"] > .05, record
        if not expect_legacy_block:
            release_helper()
        wait_for(lambda: "no GPU glass:" in log.read_text(), "helper EOF after explicit release", client)
        assert page("Panel") or page("Quick settings")
        capture("04-after-release")
        (out / "result.json").write_text(json.dumps(record, indent=2) + "\n")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True, help="Extracted or staged usr directory.")
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--expect-legacy-block", action="store_true", help="Run the negative control.")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    (args.artifacts / "result.json").unlink(missing_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.expect_legacy_block)
