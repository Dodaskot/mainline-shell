#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise snap limits with real XDG clients that enforce set_min_size."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import re
import select
import subprocess
import sys
import time

from PIL import Image

from private_bus import start_private_test
from test_desktop_decoration import FRAME_HEIGHT, build_client
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import ROOT, wait_for


NARROW, WIDE = "HEADLESS-2", "HEADLESS-1"
APP = "mainline.test.decoration-fixture"
TITLE = "Configure and commit"
TOP_GAP = 4  # the top panel floats this far below the output edge and counts it in its reserve (desktop_chrome.TOP_GAP)
PANEL, BOTTOM = 46, 28
TOP = PANEL + TOP_GAP
CONTENT = (230, 222, 240)


def exercise(artifacts, compositor, chrome):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    settings.mkdir(parents=True, mode=0o700)
    (settings / "settings.json").write_text('{"theme":"graphite","language":0,"animation":"off"}')
    (settings / "desktop.json").write_text(json.dumps({"panel_defaults": {
        "height": PANEL, "handle": BOTTOM, "dock_mode": "gesture"}}))
    control = compositor.with_name("mainline-desktop-control")
    env = dict(os.environ, GDK_BACKEND="wayland", WLR_HEADLESS_OUTPUTS="2", MAINLINE_SHELL_LIBDIR=str(control.parent),
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_DIRECT="1", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    root = Atspi.get_desktop(0)
    fixture = build_client(runtime)
    with ExitStack() as stack:
        server = stack.enter_context(process([compositor, "--headless-test"], env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland socket", server)

        def run(*args):
            return subprocess.check_output(args, env=env, timeout=4)

        run("wlr-randr", "--output", NARROW, "--custom-mode", "900x540@60Hz", "--transform", "270", "--pos", "0,0",
            "--output", WIDE, "--custom-mode", "1280x960@60Hz", "--pos", "540,0")
        desktop = stack.enter_context(process([sys.executable, "-B", chrome],
                                              env, artifacts / "desktop.log"))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ready"

        def window():
            state = json.loads(run(control, "state"))
            return next((entry for entry in state["windows"] if entry["app"] == APP), None)

        def accessible(name):
            while GLib.MainContext.default().iteration(False):
                pass

            def visit(node):
                try:
                    node.clear_cache()
                    if node.get_name() == name:
                        return node
                    for index in range(node.get_child_count()):
                        if (child := node.get_child_at_index(index)) and (found := visit(child)):
                            return found
                except GLib.Error:
                    return None

            return visit(root)

        def use_action(name):
            target = wait_for(lambda: accessible(name), name, desktop)
            assert target.get_role() == Atspi.Role.PUSH_BUTTON
            action = target.get_action_iface()
            assert action and action.do_action(0), name

        def key(code, mods=0):
            for command in (f"m {mods} 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ok"

        def capture(output, name):
            path = artifacts / (name + ".png")
            run("grim", "-o", output, path)
            with Image.open(path) as image:
                return image.convert("RGB")

        def panels(image):
            # Inspect the top bar and the visible handle in its reserved area.
            center = image.width // 2
            return [image.getpixel((4, 8)), image.getpixel((center, image.height - 14))]

        wait_for(lambda: accessible("Open dock"), "native panel accessible", desktop)
        receipt = {"scope": "private native headless Wayland, native overview and hard-minimum XDG SHM clients"}
        expected = []
        for label, minimum in (("width", (460, 420)), ("height", (220, 812))):
            run(control, "focus-output", NARROW)
            trace_path = artifacts / f"client-{label}.log"
            with trace_path.open("w") as trace, subprocess.Popen(
                    [fixture, *map(str, minimum)], env=dict(env, WAYLAND_DEBUG="client"), text=True, bufsize=1,
                    stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=trace) as client:
                def step(command=None):
                    if command:
                        client.stdin.write(command + "\n")
                        client.stdin.flush()
                    assert select.select([client.stdout], [], [], 4)[0], command
                    reply = client.stdout.readline().strip()
                    match = re.fullmatch(r"mode=(\d+) size=(\d+)x(\d+) serial=(\d+)", reply)
                    assert match and int(match[1]) == 2, reply
                    return tuple(map(int, match.groups()[1:]))

                assert step()[2]
                step("ack")
                step("paint")
                initial = wait_for(window, f"mapped {label} fixture", server)
                before = capture(NARROW, f"{label}-initial")
                assert before.size == (540, 900) and initial["output"] == NARROW, initial

                def settle():
                    # A size-changing commit can complete one configure while
                    # delivering another (e.g. activation on the target output).
                    # Start the idle-repaint check after this bounded handshake.
                    for _ in range(5):
                        if not step("sync")[2]:
                            return window()
                        step("ack")
                        step("paint")
                    raise AssertionError("Window configure handshake did not settle")

                key(106, 64)  # Super+Right
                attempted = settle()
                after = capture(NARROW, f"{label}-narrow-after-shortcut")
                neighbor = capture(WIDE, f"{label}-neighbor-after-shortcut")
                expected.append((not attempted["snap"] and attempted["rect"] == initial["rect"], f"{label} guard"))
                expected.append((panels(after) == panels(before), f"{label} panels"))
                if label == "width":
                    spill = neighbor.getpixel((20, TOP + FRAME_HEIGHT + 35)) == CONTENT
                    expected.append((not spill, "no client pixels on the neighboring output"))
                    receipt["width_spilled"] = spill
                receipt[label] = {"minimum": minimum, "initial": initial, "narrow_attempt": attempted,
                                  "panels_after": panels(after)}

                # Normalize both builds before testing the second entry point.
                key(108, 64)
                settle()
                key(15, 64)
                feedback = "This window could not fit in that half of the display."
                use_action(f"Snap right {TITLE}")
                wait_for(lambda: accessible(feedback) or window()["snap"], "narrow overview outcome", desktop)
                expected.append((accessible(feedback) is not None, f"{label} overview rejection feedback"))
                capture(NARROW, f"{label}-overview-attempt")
                key(1)
                wait_for(lambda: accessible("Window overview") is None, "overview has released its layer", desktop)
                key(108, 64)
                settle()

                run(control, "window", str(initial["id"]), "move", WIDE)
                settle()
                key(106, 64)
                mounted = settle()
                fitted = {"x": 1180, "y": TOP + FRAME_HEIGHT, "width": 640, "height": 960 - TOP - BOTTOM - FRAME_HEIGHT}
                assert mounted["snap"] == "right" and mounted["rect"] == fitted, mounted
                packed = capture(WIDE, f"{label}-wide-snap")
                assert packed.getpixel((660, TOP + FRAME_HEIGHT + 5)) == CONTENT
                assert packed.getpixel((660, TOP - 1)) != CONTENT
                assert packed.getpixel((660, packed.height - BOTTOM)) != CONTENT

                configure = re.compile(r"xdg_toplevel#\d+\.configure\(")
                count_before = len(configure.findall(trace_path.read_text()))
                for _ in range(8):
                    assert not step("paint")[2], "unchanged content commit produced a configure"
                time.sleep(.25)
                assert not step("sync")[2], "idle snap produced a configure"
                count_after = len(configure.findall(trace_path.read_text()))
                assert count_after == count_before, (count_before, count_after)
                receipt[label]["idle_configure_counts"] = [count_before, count_after]

                key(108, 64)  # First restore reaches the client through the compositor shortcut.
                restored = settle()
                assert not restored["snap"] and restored["rect"]["width"] == minimum[0] and restored["rect"]["height"] == minimum[1]
                key(106, 64)
                assert settle()["snap"] == "right"
                key(15, 64)  # Super+Tab
                action = f"Restore floating size of {TITLE}"
                wait_for(lambda: accessible(action), "accessible restore button", desktop)
                capture(WIDE, f"{label}-overview-restore")
                use_action(action)
                wait_for(lambda: not window()["snap"], "overview changes compositor window state", server)
                overview_restored = settle()
                assert overview_restored["rect"] == restored["rect"], overview_restored
                key(1)
                wait_for(lambda: accessible("Window overview") is None, "restore overview dismissed", desktop)

                if label == "width":
                    key(106, 64)
                    assert settle()["snap"] == "right"
                    run(control, "window", str(initial["id"]), "move", NARROW)
                    moved = settle()
                    capture(NARROW, "width-move-to-narrow")
                    expected.append((not moved["snap"] and moved["rect"]["width"] == minimum[0], "move to incompatible output"))
                    receipt[label]["moved_to_narrow"] = moved

                    key(108, 64)
                    settle()
                    run(control, "window", str(initial["id"]), "move", WIDE)
                    settle()
                    key(106, 64)
                    assert settle()["snap"] == "right"
                    step("minimum 700 420")
                    resized = settle()
                    expected.append((not resized["snap"] and resized["rect"]["width"] == 700, "increased client minimum"))
                    receipt[label]["increased_minimum"] = resized
                receipt[label] |= {"wide_snap": mounted, "keyboard_restore": restored, "overview_restore": overview_restored}
                client.stdin.close()
                assert client.wait(timeout=4) == 0
            wait_for(lambda: not window(), "fixture unmapped", server)

        receipt["checks"] = dict((check, value) for value, check in expected)
        (artifacts / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
        assert all(value for value, _ in expected), receipt["checks"]
        print("PASS strict width/height limits, no output spill, panel reserves and keyboard/overview restore")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compositor", type=Path, default=ROOT / "compositor/mainline-compositor")
    parser.add_argument("--chrome", type=Path, default=ROOT / "shell/session/desktop_chrome.py")
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.artifacts.resolve(), args.compositor.resolve(), args.chrome.resolve())
