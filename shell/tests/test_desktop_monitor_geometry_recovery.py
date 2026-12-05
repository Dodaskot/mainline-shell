#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Recover native panels when GDK reports its monitor geometry after hotplug."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import subprocess
import sys
import time

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import wait_for


CENTER, LEFT, RIGHT = "HEADLESS-2", "HEADLESS-1", "HEADLESS-3"
TERMINAL = "org.dodaskot.MainlineShell.Terminal"
CENTER_X, CENTER_Y = 1080, 240


def start_delayed_chrome(lib, gate):
    """Delay the GTK monitor's final origin independently of compositor state."""
    sys.path.insert(0, str(lib))
    from desktop_chrome import Gdk, GLib, main

    real_geometry = Gdk.Monitor.get_geometry
    delayed_monitor = None

    def delayed_geometry(monitor):
        nonlocal delayed_monitor
        rect = real_geometry(monitor)
        if gate.exists() and rect.x == CENTER_X:
            if delayed_monitor is None:
                print("Simulating the old GDK monitor origin", flush=True)
            delayed_monitor = monitor
            rect.x += 64
        return rect

    def release():
        nonlocal delayed_monitor
        if delayed_monitor is not None and not gate.exists():
            target, delayed_monitor = delayed_monitor, None
            print("GDK reports final monitor geometry", flush=True)
            target.notify("geometry")
        return GLib.SOURCE_CONTINUE

    Gdk.Monitor.get_geometry = delayed_geometry
    GLib.timeout_add(25, release)
    main()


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
    gate = runtime / "delay-center-gdk-geometry"
    lib = stage / "lib/mainline-shell"
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
               WLR_HEADLESS_OUTPUTS="3", GDK_BACKEND="wayland", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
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
        shell = stack.enter_context(process([sys.executable, "-B", Path(__file__).resolve(), "--delayed-chrome", lib, gate],
                                              env, chrome_log))
        stack.enter_context(process([lib.parent.parent / "bin/mainline-shell", "--desktop-page", "terminal"], env,
                                    out / "terminal.log"))
        initial = wait_for(window, "native Terminal on center", compositor)
        assert initial["output"] == CENTER, initial
        control("window", str(initial["id"]), "maximize")
        # Observe both reservations before disconnecting. Width alone also
        # succeeds on an output whose panels have not mapped yet.
        expected = dict(x=CENTER_X, y=CENTER_Y + 42, width=2560, height=1440 - 42 - 94)  # panel 38 + its 4 gap
        original = wait_for(lambda: view if (view := window()).get("maximized") and view["rect"] == expected else None,
                            "initial Terminal maximized inside the two reserved panels", compositor)
        save("01-before-disconnect")
        run("wlr-randr", "--output", CENTER, "--off")
        wait_for(lambda: window().get("output") in (LEFT, RIGHT), "same Terminal evacuated to a portrait output", compositor)
        gate.touch()
        run("wlr-randr", "--output", CENTER, "--on", "--custom-mode", mode, "--pos", position)
        wait_for(lambda: "Simulating the old GDK monitor origin" in chrome_log.read_text(), "shell sees stale GDK geometry", shell)
        unreserved = dict(x=CENTER_X, y=CENTER_Y, width=2560, height=1440)
        wait_for(lambda: window().get("output") == CENTER and window().get("rect") == unreserved,
                 "compositor restored VTE while GTK still has stale monitor geometry", compositor)
        # Let any output-ready IPC refresh run before publishing only GDK's
        # geometry signal. The second stage requires no extra compositor event.
        time.sleep(.25)
        save("02-center-temporarily-without-bars")
        gate.unlink()
        wait_for(lambda: "GDK reports final monitor geometry" in chrome_log.read_text(), "GTK publishes new origin", shell)
        try:
            restored = wait_for(lambda: view if (view := window()).get("rect") == expected else None,
                                "late GTK notification restores both panel reservations", compositor, timeout=5)
        finally:
            save("03-after-gdk-notification")
        assert restored["id"] == original["id"] and restored["pid"] == original["pid"] and restored["focused"], restored
        (out / "receipt.json").write_text(json.dumps({"before": original, "restored": restored,
             "isolated_condition": "GDK monitor geometry arrives after compositor reconnect events"}, indent=2) + "\n")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--delayed-chrome"]:
        start_delayed_chrome(Path(sys.argv[2]), Path(sys.argv[3]))
    else:
        start_private_test()
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("--stage", type=Path, required=True)
        parser.add_argument("--artifacts", type=Path, required=True)
        args = parser.parse_args()
        exercise(args.stage.resolve(), args.artifacts.resolve())
