#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check mobile overview hitboxes, reflow and actions against native Wayland windows."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import signal
from statistics import median, quantiles
import subprocess
import time

from PIL import Image

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


def exercise(stage, artifacts, gpu, ukrainian):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell/settings.json"
    settings.parent.mkdir(parents=True)
    settings.write_text(json.dumps({"theme": "daylight", "language": int(ukrainian), "effects": 2,
                                    "animation": 5, "glass_motion": False}) + "\n")
    labels = ("Домівка", "Вікна", "Активувати", "Закрити", "Вікон: {}", "Немає відкритих вікон") if ukrainian else (
        "Home", "Windows", "Focus", "Close", "Windows: {}", "No application windows")
    home_label, windows_label, focus_label, close_label, count_label, empty_label = labels
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_HELPER=str(lib / "desktop.py"),
               MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if gpu else "0", MAINLINE_SHELL_PROFILE="1",
               MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_SESSION_PROFILE="mobile", XKB_DEFAULT_LAYOUT="us",
               WLR_HEADLESS_OUTPUTS="1", LC_ALL="C.UTF-8", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")

    def run(*command):
        return subprocess.check_output(command, env=env, timeout=6)

    def state():
        return json.loads(run(lib / "mainline-desktop-control", "state"))

    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                             env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*")
                                                       if p.is_socket()), None), "private Wayland display", server)
        def resize(mode, transform, size):
            run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", f"{mode}@60Hz", "--scale", "2",
                "--transform", transform)
            output, = state()["outputs"]
            rect = output["rect"]
            assert (rect["width"], rect["height"], output["scale"]) == (*size, 2), output

        resize("720x1600", "normal", (360, 800))
        trace = artifacts / "shell.log"
        shell = stack.enter_context(process([stage / "bin/mainline-shell", "--shell"], env, trace))
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert keyboard.stdout.readline().strip() == "ready"
        Atspi.init()

        def named(parent, name):
            if parent is None:
                return None
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                parent.clear_cache()
                return next((child for index in range(parent.get_child_count())
                             if (child := parent.get_child_at_index(index)) and child.get_name() == name), None)
            except GLib.Error:
                return None

        app = wait_for(lambda: named(Atspi.get_desktop(0), "Mainline Shell"), "application accessibility", shell)

        def page(name):
            return wait_for(lambda: named(app, name), f"{name} frame", shell)

        def window_button(parent, name):
            return wait_for(lambda: named(parent, name), name, shell)

        def box(button):
            area = button.get_extents(Atspi.CoordType.WINDOW)
            return area.x, area.y, area.width, area.height

        def tap(button, size):
            x, y, w, h = box(button)
            pointer.send(f"move {x + w // 2} {y + h // 2} {size[0]} {size[1]}")
            pointer.send("press")
            pointer.send("release")

        def drag_edge(size, start, end):
            pointer.send(f"move {start} 250 {size[0]} {size[1]}")
            pointer.send("press")
            for step in range(1, 7):
                x = start + (end - start) * step // 6
                pointer.send(f"move {x} 250 {size[0]} {size[1]}")
                time.sleep(.025)
            pointer.send("release")

        def key(code):
            for pressed in (1, 0):
                keyboard.stdin.write(f"k {code} {pressed}\n")
                keyboard.stdin.flush()
                assert keyboard.stdout.readline().strip() == "ok"

        def capture(name, size):
            path = artifacts / f"{name}.png"
            run("grim", path)
            with Image.open(path) as image:
                assert image.size == tuple(v * 2 for v in size), image.size

        def overview():
            shell.send_signal(signal.SIGRTMIN + 1)
            return page(windows_label)

        home = page(home_label)
        tap(window_button(home, windows_label), (360, 800))
        empty = page(windows_label)
        wait_for(lambda: empty.get_description() == empty_label, "empty overview", shell)
        capture("empty", (360, 800))

        clients = {}
        for index in range(8):
            title = f"Mobile window {index + 1}"
            app_id = f"org.mainline.MobileOverview{index + 1}"
            client = stack.enter_context(process(["foot", "-a", app_id, "-T", title, "sleep", "120"],
                                                 env, artifacts / f"client-{index + 1}.log"))
            live = wait_for(lambda: next((row for row in state()["windows"] if row["app"] == app_id), None),
                            title, client)
            clients[title] = client, live["id"]

        frames = {}
        for name, mode, transform, size, columns in (
            ("compact", "640x1120", "normal", (320, 560), 1),
            ("portrait", "720x1600", "normal", (360, 800), 1),
            ("landscape-90", "720x1600", "90", (800, 360), 2),
            ("wide-portrait", "1080x2408", "normal", (540, 1204), 1),
            ("wide-landscape-270", "1080x2408", "270", (1204, 540), 2),
            ("portrait-return", "720x1600", "normal", (360, 800), 1),
        ):
            resize(mode, transform, size)
            frame = overview()
            expected_description = count_label.format(8)
            wait_for(lambda: frame.get_description() == expected_description, expected_description, shell)

            def sample():
                nodes = [named(frame, f"{verb}: Mobile window {i}") for i in (1, 2) for verb in (focus_label, close_label)]
                if not all(nodes):
                    return None
                first, close, second, _ = measures = [box(node) for node in nodes]
                # AT-SPI clears controls from the previous layout while a rotation is committed.
                if any(width <= 0 or height <= 0 for _, _, width, height in measures):
                    return None
                nav = named(frame, windows_label)
                if nav is None or box(nav)[1] < size[1] - 95 or box(nav)[1] >= size[1]:
                    return None
                if (first[1] == second[1]) != (columns == 2):
                    return None
                if first[0] + first[2] > close[0] or first[0] >= size[0] or second[0] >= size[0]:
                    return None
                return measures

            measures = wait_for(sample, f"{name} overview bounds", shell)
            assert all(w >= 48 and h == 48 for _, _, w, h in measures), measures
            assert all(0 <= x < x + w <= size[0] and 0 <= y < y + h < size[1]-80
                       for x, y, w, h in measures), measures
            if frames:
                assert [box[2:] for box in measures] == [box[2:] for box in frames["compact"]["controls"]], measures
            frames[name] = {"viewport": size, "transform": transform, "columns": columns, "controls": measures}
            capture(name, size)

        frame = page(windows_label)
        assert named(frame, f"{focus_label}: Mobile window 8") is None
        pointer.send("move 140 400 360 800")
        pointer.send("scroll 60")
        window_button(frame, f"{focus_label}: Mobile window 8")
        capture("scrolled", (360, 800))
        key(102)  # Home
        first = window_button(frame, f"{focus_label}: Mobile window 1")
        key(15)  # Tab into the first window action.
        wait_for(lambda: first.get_state_set().contains(Atspi.StateType.FOCUSED), "keyboard-visible focus", shell)
        key(28)  # Enter activates only that window.
        _, target = clients["Mobile window 1"]
        wait_for(lambda: any(w["id"] == target and w["focused"] for w in state()["windows"]),
                 "keyboard activation of the first window", shell)

        frame = overview()
        key(107)  # End
        close = window_button(frame, f"{close_label}: Mobile window 8")
        tap(close, (360, 800))
        last, closed_id = clients["Mobile window 8"]
        wait_for(lambda: last.poll() is not None, "selected window closed", shell)
        wait_for(lambda: frame.get_description() == count_label.format(7), "live overview count updated", shell)
        assert {w["id"] for w in state()["windows"]} == {item[1] for item in clients.values()} - {closed_id}
        capture("after-close", (360, 800))
        key(1)  # Escape follows the mobile Back route.
        page(home_label)

        overview()
        drag_edge((360, 800), 355, 310)
        page(windows_label)
        drag_edge((360, 800), 355, 230)
        page(home_label)
        resize("1080x2408", "270", (1204, 540))
        overview()
        drag_edge((1204, 540), 5, 135)
        page(home_label)
        time.sleep(.15)
        presented = re.findall(r"shell-profile presented frame=(\d+) flags=(\d+) commit_us=(\d+)"
                               r"(?: dispatch_us=(\d+))?[^\n]* present_ns=(\d+) refresh_ns=(\d+)",
                               trace.read_text())
        assert len(presented) > 5, "native compositor did not send presentation feedback"
        times = [int(entry[4]) for entry in presented]
        assert all(previous <= current for previous, current in zip(times, times[1:])), times
        commits = [int(entry[2]) for entry in presented]
        dispatches = [int(entry[3]) for entry in presented if entry[3]]
        assert dispatches, "no presentation feedback was linked to overview input"
        return {"views": frames, "scale": 2, "language": "uk" if ukrainian else "en",
                "focused_window": target, "closed_window": closed_id,
                "presentation": {"samples": len(presented), "flags": sorted({int(entry[1]) for entry in presented}),
                                 "refresh_ns": sorted({int(entry[5]) for entry in presented}),
                                 "commit_median_us": median(commits), "commit_p95_us": quantiles(commits, n=20)[18],
                                 "input_samples": len(dispatches), "input_median_us": median(dispatches)},
                "actions": ["open from Home", "native overview", "wheel scroll", "Home/End", "Tab/Enter activation",
                            "pointer close", "Escape to Home", "edge drag cancels below threshold", "edge Back on both sides"]}


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--gpu", action="store_true", help="start the staged glass helper")
    parser.add_argument("--ukrainian", action="store_true", help="exercise longer localized actions")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    receipt = exercise(args.stage.resolve(), args.artifacts.resolve(), args.gpu, args.ukrainian)
    (args.artifacts / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps(receipt))
