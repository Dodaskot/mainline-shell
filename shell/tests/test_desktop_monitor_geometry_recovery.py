#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Restore one native output, its own panels and the maximized client after hotplug."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import signal
import subprocess
import sys

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import wait_for


CENTER, LEFT, RIGHT = "HEADLESS-2", "HEADLESS-1", "HEADLESS-3"
TERMINAL = "qa.native-output-geometry"
CENTER_X, CENTER_Y = 1080, 240


def exercise(stage, out):
    out.mkdir(parents=True, exist_ok=True)
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    settings.mkdir(parents=True, mode=0o700)
    (settings / "settings.json").write_text('{"theme":"graphite","language":0,"animation":"off"}')
    center = f'connector:{CENTER}:["", "", ""]'
    profile = settings / "desktop.json"
    profile.write_text(json.dumps({"panels": {center: {"height": 38, "dock_mode": "always"}},
                                  "displays": {center: {"position": [CENTER_X, CENTER_Y]}}}))
    lib = stage / "lib/mainline-shell"
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
               WLR_HEADLESS_OUTPUTS="3", GDK_BACKEND="wayland", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   env=env, stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    root = Atspi.get_desktop(0)

    def panels():
        while GLib.MainContext.default().iteration(False):
            pass
        found = {}
        root.clear_cache()
        for index in range(root.get_child_count()):
            node = root.get_child_at_index(index)
            if node is None:
                continue
            try:
                title = node.get_name()
                if title and title.startswith("Mainline Shell panel — "):
                    node.clear_cache()
                    if node.get_child_count() >= 2:
                        found[title.removeprefix("Mainline Shell panel — ")] = node.get_process_id()
            except GLib.Error:
                continue  # The renderer can disappear between the enumeration and its D-Bus response.
        return found
    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, out / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland socket", compositor)

        def run(*cmd):
            return subprocess.check_output(cmd, env=env, timeout=4)

        def control(*cmd):
            return run(lib / "mainline-desktop-control", *cmd)

        def state():
            return json.loads(control("state"))

        def window():
            return next((entry for entry in state()["windows"] if entry["app"] == TERMINAL), {})

        def save(label):
            (out / (label + ".json")).write_text(json.dumps(state(), indent=2) + "\n")
            if any(item["name"] == CENTER and item["active"] for item in state()["outputs"]):
                run("grim", "-o", CENTER, out / (label + ".png"))

        mode = "2560x1440@60Hz"
        position = f"{CENTER_X},{CENTER_Y}"
        run("wlr-randr", "--output", LEFT, "--custom-mode", "1920x1080@60Hz", "--transform", "90", "--pos", "0,0",
            "--output", CENTER, "--custom-mode", mode, "--pos", position,
            "--output", RIGHT, "--custom-mode", "1920x1080@60Hz", "--transform", "270", "--pos", "3640,0")
        control("focus-output", CENTER)
        chrome_log = out / "chrome.log"
        shell = stack.enter_context(process([sys.executable, "-B", lib / "desktop_chrome.py"], env, chrome_log))
        original_panels = wait_for(lambda: found if set(found := panels()) == {LEFT, CENTER, RIGHT} else None,
                                   "all three accessible panel applications", shell)
        stack.enter_context(process(["foot", "-a", TERMINAL, "sleep", "120"], env, out / "client.log"))
        initial = wait_for(window, "external client on centre", compositor)
        assert initial["output"] == CENTER, initial
        control("window", str(initial["id"]), "maximize")
        # Observe both reservations before disconnecting. Width alone also
        # succeeds on an output whose panels have not mapped yet.
        top, bottom, caption = 38 + 4, 84 + 10, 38
        # The control protocol returns Foot's client area below its compositor-drawn title bar.
        expected = dict(x=CENTER_X, y=CENTER_Y + top + caption, width=2560, height=1440 - top - caption - bottom)
        try:
            original = wait_for(lambda: view if (view := window()).get("maximized") and view["rect"] == expected else None,
                                "initial client maximized inside the two reserved panels", compositor)
        except RuntimeError:
            save("unexpected-work-area")
            raise
        save("01-before-disconnect")
        run("wlr-randr", "--output", CENTER, "--off")
        wait_for(lambda: window().get("output") in (LEFT, RIGHT), "same client evacuated to a portrait output", compositor)
        wait_for(lambda: panels() == {n: original_panels[n] for n in (LEFT, RIGHT)},
                 "only centre renderer exits", shell)
        save("02-output-disconnected")
        run("wlr-randr", "--output", CENTER, "--on", "--custom-mode", mode, "--pos", position)
        restored = wait_for(lambda: view if (view := window()).get("rect") == expected else None,
                            "restored window obeys the output profile and both reservations", compositor)
        replacements = wait_for(lambda: found if set(found := panels()) == set(original_panels) else None,
                                "new renderer for reconnected output", shell)
        assert replacements[CENTER] != original_panels[CENTER]
        assert all(replacements[n] == original_panels[n] for n in (LEFT, RIGHT))
        save("03-after-reconnection")
        # Kill a child of this private coordinator and verify supervision is per output.
        pid = replacements[CENTER]
        owned = Path(f"/proc/{shell.pid}/task/{shell.pid}/children").read_text().split()
        assert str(pid) in owned and Path(f"/proc/{pid}/exe").resolve() == (lib / "mainline-shell").resolve()
        os.kill(pid, signal.SIGTERM)
        restarted = wait_for(lambda: found if set(found := panels()) == set(replacements)
                             and found[CENTER] != pid else None, "only centre renderer restarted", shell)
        assert all(restarted[n] == replacements[n] for n in (LEFT, RIGHT))
        assert restored["id"] == original["id"] and restored["pid"] == original["pid"] and restored["focused"], restored
        (out / "receipt.json").write_text(json.dumps({"before": original, "restored": restored,
             "initial_panels": original_panels, "reconnected": replacements, "restarted": restarted}, indent=2) + "\n")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    exercise(args.stage.resolve(), args.artifacts.resolve())
