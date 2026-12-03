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
LEFT, RIGHT = "HEADLESS-1", "HEADLESS-2"
PAINT = (0xe6, 0xde, 0xf0)
MARKER = (0x34, 0xed, 0xa4)


def exercise(stage, evidence, scale, reduced, transfer):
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
               WLR_HEADLESS_OUTPUTS="2" if transfer else "1", MAINLINE_TRACE_INPUT="1", LC_ALL="C.UTF-8",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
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

        cli("wlr-randr", "--output", LEFT, "--custom-mode", f"{round(WIDTH * scale)}x{round(HEIGHT * scale)}@60Hz",
            "--scale", str(scale), "--pos", "0,0")
        layout_width, layout_height = WIDTH, HEIGHT
        if transfer:
            cli("wlr-randr", "--output", RIGHT, "--custom-mode", "1600x1200@60Hz",
                "--scale", "1.25", "--transform", "90", "--pos", "1280,0")
            layout_width, layout_height = 2240, 1280
            (evidence / "x11-display.txt").write_bytes(cli("xdpyinfo"))
        cli(control, "focus-output", LEFT)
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
            capture_top, capture_height = 0, layout_height
            if transfer:
                capture_top, capture_height = 220, 570
                cli("grim", "-l", "1", "-s", "1", "-g", f"0,{capture_top} {layout_width}x{capture_height}", path)
            else:
                cli("grim", "-l", "1", "-o", LEFT, path)
            ended = time.monotonic()
            capture_scale = 1 if transfer else scale
            with Image.open(path) as frame:
                assert frame.size == (round(layout_width * capture_scale), round(capture_height * capture_scale)), frame.size
                red, green, blue = frame.convert("RGB").split()

                def colour_bounds(colour):
                    channels = [channel.point([255 if index == part else 0 for index in range(256)])
                                for channel, part in zip((red, green, blue), colour)]
                    bounds = ImageChops.multiply(ImageChops.multiply(channels[0], channels[1]), channels[2]).getbbox()
                    return [round(coord / capture_scale, 2) + (capture_top if index % 2 else 0)
                            for index, coord in enumerate(bounds)] if bounds else None

                bounds, marker = colour_bounds(PAINT), colour_bounds(MARKER)
            return {"start": started, "end": ended, "box": bounds, "marker": marker}

        def press(marker):
            left, top, right, bottom = marker
            x = round((left + right) / 2)
            y = round((top + bottom) / 2)
            old = len(events("press"))
            pointer.send(f"move {x} {y} {layout_width} {layout_height}")
            pointer.send("press")
            pointer.send("release")
            received = wait_for(lambda: events("press")[-1] if len(events("press")) > old else None,
                                "X11 ButtonPress delivered from virtual Wayland pointer", server)
            assert received["marker"], (marker, received)
            return {"layout": [x, y], "x11": received}

        def between(frame, endpoints):
            lower, upper = sorted(endpoints)
            return frame["marker"] and lower + 20 < frame["box"][0] < upper - 20

        def press_in_motion(frame, label, endpoints):
            if frame is not None:
                left, top, right, bottom = frame["box"]
                pointer.send(f"move {round((left + right) / 2)} {round((top + bottom) / 2)} {layout_width} {layout_height}")
            pointer.send("press")
            try:
                frozen = capture(label)
                assert between(frozen, endpoints), frozen
                left, top, right, bottom = frozen["marker"]
                x, y = round((left + right) / 2), round((top + bottom) / 2)
                old = len(events("press"))
                pointer.send(f"move {x} {y} {layout_width} {layout_height}")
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

        if transfer:
            def move(output, label):
                origin = window()
                count = len(events("configure"))
                start = time.monotonic()
                cli(control, "window", str(initial["id"]), "move", output)
                target = wait_for(lambda: current if (current := window()) and current["output"] == output else None,
                                  "Xwayland window is logically assigned to the destination", server)
                rect = target["rect"]
                assert target["id"] == initial["id"] and target["pid"] == client.pid
                assert (rect["width"], rect["height"]) == (origin["rect"]["width"], origin["rect"]["height"]), target
                pair = (origin["rect"]["x"], rect["x"])
                # Sample the path under a stationary cursor. A full-size capture can
                # take long enough for the interpolating window to move past it.
                x = round(pair[0] + (pair[1] - pair[0]) * .45)
                y = round(origin["rect"]["y"] + (rect["y"] - origin["rect"]["y"]) * .45 + rect["height"] * .45)
                if not reduced:
                    pointer.send(f"move {x} {y} {layout_width} {layout_height}")
                probe = evidence / f"{label}-path-probe.png"
                held = None
                while time.monotonic() < start + .55:
                    cli("grim", "-l", "0", "-s", "1", "-g", f"{x},{y} 2x2", probe)
                    with Image.open(probe) as image:
                        on_path = image.convert("RGB").getpixel((0, 0)) in (PAINT, MARKER)
                    if on_path:
                        held = press_in_motion(None, f"{label}-held", pair)
                        relative = held["x11"]
                        px, py = held["layout"]
                        left, top, _, _ = held["painted"]["box"]
                        assert abs(relative["x"] - (px - left)) <= 2, held
                        assert abs(relative["y"] - (py - top)) <= 2, held
                        assert abs(relative["root_x"] - relative["x"] - rect["x"]) <= 1, (held, target)
                        assert abs(relative["root_y"] - relative["y"] - rect["y"]) <= 1, (held, target)
                        break
                assert bool(held) != reduced, (label, held)
                configure = wait_for(lambda: next((record for record in events("configure")[count:]
                                                    if record["x"] == rect["x"] and record["y"] == rect["y"]
                                                    and record["width"] == rect["width"] and record["height"] == rect["height"]), None),
                                     "real X11 ConfigureNotify for the destination", server)
                if held:
                    time.sleep(.48)
                settled = capture(f"{label}-settled")
                left, top, right, bottom = settled["box"]
                for recorded, expected in zip((left, top, right, bottom),
                                              (rect["x"], rect["y"], rect["x"] + rect["width"], rect["y"] + rect["height"])):
                    assert abs(recorded - expected) <= 1, (settled, target)
                click = press(settled["marker"])
                assert click["x11"]["root_x"] == click["layout"][0] and click["x11"]["root_y"] == click["layout"][1], click
                assert (click["x11"]["x"], click["x11"]["y"]) == (initial_click["x11"]["x"], initial_click["x11"]["y"]), click
                return {"target": target, "configure": configure, "mid_click": held, "probe_point": [x, y],
                        "settled": settled, "settled_click": click}

            forward = move(RIGHT, "02-transfer-right")
            reverse = move(LEFT, "03-transfer-left")
            assert window()["rect"] == initial["rect"], window()
            report = {"compositor_sha256": hashlib.sha256(compositor.read_bytes()).hexdigest(),
                      "reduced": reduced, "outputs": json.loads(cli("wlr-randr", "--json")),
                      "before": initial, "initial_click": initial_click, "forward": forward, "reverse": reverse}
            (evidence / "receipt.json").write_text(json.dumps(report, indent=2) + "\n")
            print("PASS", "discrete mixed-scale Xwayland move" if reduced else "mixed-scale Xwayland surface transfer")
            return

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
                mid_click = press_in_motion(sampled, "snap-intermediate-held", (0, floating["box"][0]))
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
                    restore_middle = press_in_motion(frame, "restore-intermediate-held", (0, floating["box"][0]))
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
    ap.add_argument("--transfer", action="store_true")
    args = ap.parse_args()
    if args.transfer and args.scale != 1.0:
        ap.error("Transfer uses fixed 100% and 125% outputs")
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.scale, args.reduced, args.transfer)
