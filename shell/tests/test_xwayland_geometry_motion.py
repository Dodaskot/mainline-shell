#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Measure Xwayland placements with an external Xlib client in private Mainline."""
import argparse
from contextlib import ExitStack, closing
import hashlib
import json
import os
from pathlib import Path
import select
import subprocess
import time

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


HERE = Path(__file__).parent
WIDTH, HEIGHT = 1280, 720
PAINT = (0xe6, 0xde, 0xf0)
MARKER = (0x34, 0xed, 0xa4)


def exercise(stage, evidence, scale, reduced):
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = runtime / "config/mainline-shell"
    config.mkdir(mode=0o700, parents=True)
    (config / "settings.json").write_text(json.dumps({"language": 0, "theme": "graphite",
                                                     "animation": "off" if reduced else "fade"}))
    (config / "desktop.json").write_text('{"panel_defaults":{"motion_ms":440}}')
    discovery = runtime / "x11-runtime"
    launcher = runtime / "discover-session"
    launcher.write_text('#!/bin/sh\nset -eu\nprintf "%s\\n" "$DISPLAY" "$XAUTHORITY" > "$1"\nexec /usr/bin/sleep 120\n')
    launcher.chmod(0o700)
    binary = runtime / "x11-probe"
    journal = evidence / "x11-events.jsonl"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", HERE / "xwayland-geometry-client.c",
                    "-lX11", "-o", binary], check=True)
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_XWAYLAND="1", MAINLINE_SHELL_DESKTOP="1",
               WLR_HEADLESS_OUTPUTS="1", LC_ALL="C.UTF-8", DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    with ExitStack() as stack:
        compositor = lib / "mainline-compositor"
        server = stack.enter_context(process([compositor, "--headless-test", "--", launcher, discovery], env,
                                             evidence / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                                          "private native Wayland", server)
        wait_for(lambda: discovery.exists() and discovery.stat().st_size, "private Xwayland display environment", server)
        display, authority = discovery.read_text().splitlines()
        assert Path(authority).parent == runtime and Path(authority).stat().st_mode & 0o777 == 0o600
        env.update(DISPLAY=display, XAUTHORITY=authority)
        control = lib / "mainline-desktop-control"

        def cli(*command):
            return subprocess.check_output(command, env=env, timeout=5)

        cli("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", f"{round(WIDTH * scale)}x{round(HEIGHT * scale)}@60Hz",
            "--scale", str(scale), "--pos", "0,0")
        cli(control, "focus-output", "HEADLESS-1")
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        log = stack.enter_context((evidence / "x11-client.log").open("w"))
        client = stack.enter_context(subprocess.Popen([binary, journal], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                                         stderr=log, text=True, bufsize=1))
        stack.callback(client.terminate)
        assert select.select([client.stdout], [], [], 5)[0] and client.stdout.readline().strip() == "ready", "real X11 client failed"

        def ask(command):
            client.stdin.write(command + "\n")
            client.stdin.flush()
            assert select.select([client.stdout], [], [], 3)[0] and client.stdout.readline().strip() == "ok", command

        def events(kind=None):
            records = [json.loads(line) for line in journal.read_text().splitlines()]
            return [item for item in records if kind is None or item["event"] == kind]

        def window():
            windows = json.loads(cli(control, "state"))["windows"]
            return next((w for w in windows if w["title"] == "Mainline external X11 geometry fixture"), None)

        def capture(basename):
            path = evidence / f"{basename}.png"
            started = time.monotonic()
            cli("grim", "-l", "1", "-o", "HEADLESS-1", path)
            ended = time.monotonic()
            with Image.open(path) as frame:
                assert frame.size == (round(WIDTH * scale), round(HEIGHT * scale)), frame.size
                red, green, blue = frame.convert("RGB").split()

                def colour_bounds(colour):
                    channels = [channel.point([255 if index == part else 0 for index in range(256)])
                                for channel, part in zip((red, green, blue), colour)]
                    bounds = ImageChops.multiply(ImageChops.multiply(channels[0], channels[1]), channels[2]).getbbox()
                    return [round(coord / scale, 2) for coord in bounds] if bounds else None

                bounds, marker = colour_bounds(PAINT), colour_bounds(MARKER)
            return {"start": started, "end": ended, "box": bounds, "marker": marker}

        def press(marker):
            left, top, right, bottom = marker
            x = round((left + right) / 2)
            y = round((top + bottom) / 2)
            old = len(events("press"))
            pointer.send(f"move {x} {y} {WIDTH} {HEIGHT}")
            pointer.send("press")
            pointer.send("release")
            received = wait_for(lambda: events("press")[-1] if len(events("press")) > old else None,
                                "X11 ButtonPress delivered from virtual Wayland pointer", server)
            assert received["marker"], (marker, received)
            return {"layout": [x, y], "x11": received}

        def press_in_motion(frame, label, floating_left):
            left, top, right, bottom = frame["box"]
            pointer.send(f"move {round((left + right) / 2)} {round((top + bottom) / 2)} {WIDTH} {HEIGHT}")
            pointer.send("press")
            try:
                frozen = capture(label)
                assert 20 < frozen["box"][0] < floating_left - 20, frozen
                left, top, right, bottom = frozen["marker"]
                x, y = round((left + right) / 2), round((top + bottom) / 2)
                old = len(events("press"))
                pointer.send(f"move {x} {y} {WIDTH} {HEIGHT}")
                pointer.send("right-press")
                pointer.send("right-release")
                result = wait_for(lambda: next((record for record in events("press")[old:] if record["button"] == 3), None),
                                  "X11 ButtonPress on the held intermediate client", server)
                assert result["marker"], (frozen, x, y, result)
                return {"layout": [x, y], "x11": result, "painted": frozen}
            finally:
                pointer.send("release")

        initial = wait_for(window, "mapped Xwayland client", server)
        assert initial["pid"] == client.pid and initial["rect"]["width"] == 320 and initial["rect"]["height"] == 210, initial
        time.sleep(.48)
        floating = capture("01-floating")
        assert floating["box"], floating
        initial_click = press(floating["marker"])
        ask("freeze")
        before_configure = len(events("configure"))
        before_paint = len(events("paint"))
        start = time.monotonic()
        cli(control, "window", str(initial["id"]), "snap-left")

        def snapped_configure():
            return next((event for event in events("configure")[before_configure:]
                         if event["width"] == 640 and event["height"] > initial["rect"]["height"]), None)

        confirmed = wait_for(snapped_configure, "real X11 ConfigureNotify for the snap", server)
        samples = []
        mid_click = None
        while time.monotonic() < start + .52:
            sampled = capture(f"snap-during-repaint-hold-{len(samples):02d}")
            samples.append(sampled)
            if sampled["marker"] and 25 < sampled["box"][0] < floating["box"][0] - 25:
                mid_click = press_in_motion(sampled, "snap-intermediate-held", floating["box"][0])
                break

        assert len(events("paint")) == before_paint, "fixture repainted while held"
        assert bool(mid_click) != reduced, (mid_click, samples)
        if reduced:
            assert any(row["box"] and row["box"][0] <= 1 and row["box"][2] <= 321 for row in samples), samples
        before_client_repaint = window()
        ask("paint")
        time.sleep(.46)
        snapped = capture("02-snapped-and-repainted")
        assert abs(snapped["box"][0]) <= 1 and abs(snapped["box"][2] - 640) <= 1, snapped
        snapped_click = press(snapped["marker"])

        before_configure = len(events("configure"))
        cli(control, "window", str(initial["id"]), "unsnap")
        restore_configure = wait_for(lambda: next((event for event in events("configure")[before_configure:]
                                                   if event["width"] == 320 and event["height"] == 210), None),
                                     "real X11 client receives floating configure", server)
        ask("paint")
        restore_middle = None
        if not reduced:
            deadline = time.monotonic() + .42
            sample = 0
            while time.monotonic() < deadline:
                frame = capture(f"restore-moving-{sample:02d}")
                sample += 1
                if frame["marker"] and 25 < frame["box"][0] < floating["box"][0] - 25:
                    restore_middle = press_in_motion(frame, "restore-intermediate-held", floating["box"][0])
                    break
            assert restore_middle, "no intermediate X11 surface and app input during restore"
        time.sleep(.48)
        restored = capture("03-restored")
        assert restored["box"] == floating["box"], (floating, restored)
        final_click = press(restored["marker"])
        final = window()
        assert final["id"] == initial["id"] and final["pid"] == initial["pid"] and final["rect"] == initial["rect"], final
        report = {"compositor_sha256": hashlib.sha256(compositor.read_bytes()).hexdigest(), "scale": scale, "reduced": reduced,
                  "output": json.loads(cli("wlr-randr", "--json")), "before": initial, "after": final,
                  "configure": confirmed, "window_before_client_repaint": before_client_repaint,
                  "restore_configure": restore_configure, "mid_click": mid_click, "snap_samples": samples,
                  "restore_middle": restore_middle,
                  "floating": floating, "snapped": snapped, "restored": restored,
                  "clicks": [initial_click, snapped_click, final_click]}
        (evidence / "receipt.json").write_text(json.dumps(report, indent=2) + "\n")
        print("PASS", "managed Xwayland placement with reduced motion" if reduced else "live X11 transition", "at", scale)


if __name__ == "__main__":
    start_private_test()
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", type=Path, required=True)
    ap.add_argument("--artifacts", type=Path, required=True)
    ap.add_argument("--scale", type=float, choices=(1.0, 1.25), default=1.0)
    ap.add_argument("--reduced", action="store_true")
    args = ap.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.scale, args.reduced)
