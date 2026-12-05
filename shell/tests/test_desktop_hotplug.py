#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify output evacuation and recovery with real Wayland windows."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

from test_motion_wayland import process
from test_sway_session import wait_for
from private_bus import start_private_test


ROOT = Path(__file__).resolve().parents[2]
LEFT, CENTER, RIGHT = ("HEADLESS-1", "HEADLESS-2", "HEADLESS-3")


def exercise(artifacts, compositor, stage):
    with ExitStack() as stack:
        runtime = Path(os.environ["XDG_RUNTIME_DIR"])
        config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
        config.mkdir(parents=True, mode=0o700)
        displays = {
            LEFT: {"position": [0, 0], "transform": "270"},
            CENTER: {"position": [720, 240], "mode": [2560, 1440, 60000]},
            RIGHT: {"position": [3280, 0], "transform": "90"},
        }
        (config / "desktop.json").write_text(json.dumps({"displays": {
            'connector:' + name + ':["", "", ""]': value for name, value in displays.items()
        }}))
        # wlroots' headless backend only exposes custom modes. Override the two
        # edges a real monitor supplies: late EDID advertisement and a rejected
        # transaction. Every normal list/apply goes through the installed client.
        advertised = runtime / "qhd-available"
        reject_restore = runtime / "reject-next-profile-restore"
        rejected = runtime / "profile-restore-rejected"
        real_lib = stage / "lib/mainline-shell"
        real_helper = real_lib / "mainline-shell-output-modes"
        prefix = runtime / "fixture/usr"
        lib = prefix / "lib/mainline-shell"
        lib.mkdir(parents=True)
        (prefix / "bin").symlink_to(stage / "bin")
        for item in real_lib.iterdir():
            if item.name != real_helper.name:
                (lib / item.name).symlink_to(item)
        helper = lib / real_helper.name
        randr = shutil.which("wlr-randr")
        helper.write_text(f"""#!{sys.executable}
from pathlib import Path
import os
import subprocess
import sys

real = {str(real_helper)!r}
args = sys.argv[1:]
if args == ["--list"]:
    sys.stdout.write(subprocess.check_output([real, *args], text=True))
    if Path({str(advertised)!r}).is_file():
        print("mode\\t{CENTER}\\t2560\\t1440\\t60000\\t1")
elif args[:3] == ["--apply", "--output", {CENTER!r}] and "--position" in args and Path({str(reject_restore)!r}).is_file():
    Path({str(rejected)!r}).touch()
    sys.exit("Fixture rejected the monitor configuration")
elif args == ["--apply", "--output", {CENTER!r}, "--mode", "2560", "1440", "60000"] and Path({str(advertised)!r}).is_file():
    os.execv({randr!r}, [{randr!r}, "--output", {CENTER!r}, "--custom-mode", "2560x1440@60Hz"])
else:
    os.execv(real, [real, *args])
""")
        helper.chmod(0o700)
        env = dict(os.environ, XDG_RUNTIME_DIR=str(runtime), HOME=str(runtime),
                   XDG_CONFIG_HOME=str(config.parent), XDG_CACHE_HOME=str(runtime / "cache"),
                   XDG_DATA_HOME=str(runtime / "data"), XDG_DATA_DIRS=f"{stage}/share:/usr/share",
                   PATH=f"{prefix / 'bin'}:{os.environ['PATH']}",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system",
                   MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_NESTED="1",
                   WLR_HEADLESS_OUTPUTS="3", GTK_USE_PORTAL="0", GIO_USE_VFS="local")
        for key in ("SWAYSOCK", "DISPLAY", "WAYLAND_DISPLAY", "WAYLAND_SOCKET"):
            env.pop(key, None)
        session = stack.enter_context(process(
            [compositor, "--headless-test", "--", lib / "native-session-start"],
            env, artifacts / "session.log"))
        start = lambda test, label: wait_for(test, label, session)
        display = start(lambda: next((path.name for path in runtime.glob("wayland-*") if path.is_socket()), None),
                        "Wayland display")
        env["WAYLAND_DISPLAY"] = display
        control = compositor.with_name("mainline-desktop-control")

        def run(*args):
            return subprocess.check_output(args, text=True, env=env, timeout=4)

        def state():
            return json.loads(run(control, "state"))

        def view(app):
            return next((entry for entry in state()["windows"]
                         if entry["app"] == app and entry["rect"]["width"]), {})

        def output(name):
            return next((item for item in state()["outputs"] if item["name"] == name), {})

        def capture(label):
            (artifacts / f"{label}.json").write_text(json.dumps(state(), indent=2) + "\n")

        def launch(app, display_name):
            run(control, "focus-output", display_name)
            stack.enter_context(process(["foot", f"--app-id={app}", "/usr/bin/bash", "--noprofile", "--norc"],
                                        env, artifacts / f"{app}.log"))
            return start(lambda: view(app) if view(app).get("output") == display_name else None, app)

        for name, transform in ((LEFT, "270"), (RIGHT, "90")):
            start(lambda: output(name).get("transform") == transform, f"{name} profile")
        run("wlr-randr", "--output", CENTER, "--custom-mode", "2560x1440@60Hz")
        run(control, "workspace", CENTER, "4")
        launch("left-terminal", LEFT)
        launch("right-terminal", RIGHT)
        parked = launch("keep-terminal", CENTER)
        moved = launch("move-terminal", CENTER)
        run(control, "window", str(parked["id"]), "fullscreen")
        start(lambda: view("keep-terminal").get("fullscreen") and
              view("keep-terminal")["rect"]["width"] > 2400, "fullscreen on central output")
        fixed_left = view("left-terminal")["rect"]
        fixed_right = view("right-terminal")["rect"]
        capture("before")
        run("wlr-randr", "--output", CENTER, "--off")
        start(lambda: view("keep-terminal").get("output") not in (None, CENTER) and
              view("move-terminal").get("output") not in (None, CENTER), "both windows evacuated")
        assert view("keep-terminal")["fullscreen"]
        capture("disconnected")
        assert view("left-terminal")["rect"] == fixed_left
        assert view("right-terminal")["rect"] == fixed_right
        time.sleep(.2)

        # A manual workspace move cancels the origin for the selected window only.
        run(control, "move-workspace", str(moved["id"]), "6")
        fallback = view("move-terminal")["output"]
        run("wlr-randr", "--output", CENTER, "--on", "--custom-mode", "1280x720@60Hz", "--pos", "720,240")
        start(lambda: view("keep-terminal").get("output") == CENTER, "original output automatically restored")
        area = output(CENTER)
        assert area["current_mode"]["width"] == 1280 and area["current_mode"]["height"] == 720, area
        assert view("keep-terminal")["fullscreen"]
        assert view("keep-terminal")["workspace"] == 4
        assert view("move-terminal")["output"] == fallback and view("move-terminal")["workspace"] == 6
        capture("returned-720p")
        run(control, "window", str(parked["id"]), "fullscreen")
        start(lambda: not view("keep-terminal").get("fullscreen"), "left fullscreen")
        time.sleep(.3)
        assert output(CENTER)["current_mode"]["width"] == 1280
        advertised.touch()
        start(lambda: output(CENTER).get("current_mode", {}).get("width") == 2560, "QHD restored after discovery")
        capture("returned-qhd")
        advertised.unlink()
        run("wlr-randr", "--output", CENTER, "--off")
        time.sleep(.2)
        run("wlr-randr", "--output", CENTER, "--on", "--custom-mode", "1280x720@60Hz", "--pos", "720,240")
        time.sleep(.3)
        run("wlr-randr", "--output", CENTER, "--custom-mode", "1024x768@60Hz")
        advertised.touch()
        time.sleep(3)
        assert output(CENTER)["current_mode"]["width"] == 1024
        capture("manual-mode")

        # A session lock or another transient rejection must not mark the output's
        # profile applied. An independent desktop change triggers a fresh attempt.
        advertised.unlink()
        run("wlr-randr", "--output", CENTER, "--off")
        start(lambda: not output(CENTER).get("active"), "output removed before transient failure")
        time.sleep(.2)
        reject_restore.touch()
        run("wlr-randr", "--output", CENTER, "--on", "--custom-mode", "1280x720@60Hz", "--pos", "12,34")
        start(rejected.exists, "initial saved layout transaction rejected")
        assert output(CENTER)["rect"]["x"] == 12
        capture("first-profile-apply-failed")
        reject_restore.unlink()
        run("wlr-randr", "--output", RIGHT, "--pos", "3281,0")
        start(lambda: output(CENTER)["rect"]["x"] == 720 and output(CENTER)["rect"]["y"] == 240,
              "failed profile is retried on the next desktop event")
        assert output(RIGHT)["rect"]["x"] == 3281
        capture("profile-recovered")
        print("PASS output evacuation, workspace restoration, late QHD, manual changes and failed profile retry")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--compositor", type=Path, default=ROOT / "compositor/mainline-compositor")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.artifacts, args.compositor.resolve(), args.stage.resolve())
