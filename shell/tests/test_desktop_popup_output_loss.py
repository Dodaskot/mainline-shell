#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise live desktop popup/focus lifecycle through output removal and reconnect."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import select
import subprocess
import sys
import time

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


CENTER, LEFT, RIGHT = "HEADLESS-2", "HEADLESS-1", "HEADLESS-3"
APPS = {output: "qa.popup-hotplug-" + label for output, label in ((CENTER, "center"), (LEFT, "left"), (RIGHT, "right"))}
MIXED_LAYOUT = {
    LEFT: ("2560x1440@60Hz", "90", "2", 0, 0),
    CENTER: ("1920x1080@60Hz", "normal", "1", 720, 120),
    RIGHT: ("1440x1100@60Hz", "normal", "1", 2640, 0),
}
OWNER_LAYOUT = {
    LEFT: ("1920x1080@60Hz", "90", "1", 0, 0),
    CENTER: ("2560x1440@60Hz", "normal", "1", 1080, 240),
    RIGHT: ("1920x1080@60Hz", "270", "1", 3640, 0),
}
PANEL_HEIGHT, PANEL_GAP = 64, 4


def run_test(stage, directory, layout=MIXED_LAYOUT):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    directory.mkdir(parents=True, exist_ok=True)
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    conf = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    conf.mkdir(parents=True, mode=0o700)
    (conf / "settings.json").write_text('{"theme":"graphite","language":0,"animation":"off"}')
    identity = f'connector:{CENTER}:["", "", ""]'
    profile = conf / "desktop.json"
    center_mode, center_transform, center_scale, center_x, center_y = layout[CENTER]
    profile.write_text(json.dumps({"panels": {identity: {"height": PANEL_HEIGHT, "handle": 42, "dock_mode": "gesture"}},
                                  "displays": {identity: {"position": [center_x, center_y]}}}))
    lib = stage / "lib/mainline-shell"
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
               WLR_HEADLESS_OUTPUTS="3", GDK_BACKEND="wayland", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    registry = Atspi.get_desktop(0)

    def panel_app(display):
        registry.clear_cache()
        for index in range(registry.get_child_count()):
            app = registry.get_child_at_index(index)
            try:
                if app and app.get_name() == "Mainline Shell panel — " + display:
                    return app
            except GLib.Error:
                continue
        return None

    def find(name, role, display=None):
        def visit(node):
            if node is None:
                return None
            try:
                node.clear_cache()
                if node.get_name() == name and node.get_role() == role and node.get_state_set().contains(Atspi.StateType.SHOWING):
                    return node
                for index in range(node.get_child_count()):
                    if child := visit(node.get_child_at_index(index)):
                        return child
            except GLib.Error:
                return None
        while GLib.MainContext.default().iteration(False):
            pass
        return visit(registry if display is None else panel_app(display))

    def dock_updates():
        node = find("Updates", Atspi.Role.PUSH_BUTTON, LEFT)
        if node is None:
            return None
        try:
            parent = node.get_parent()
            return node if parent and parent.get_name() == "Dock" and parent.get_role() == Atspi.Role.FRAME else None
        except GLib.Error:
            return None

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, directory / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland socket", compositor)
        os.environ["WAYLAND_DISPLAY"] = env["WAYLAND_DISPLAY"]

        def run(*cmd):
            return subprocess.check_output(cmd, env=env, timeout=4)

        control = lib / "mainline-desktop-control"

        def state():
            return json.loads(run(control, "state"))

        def output(name):
            return next((output for output in state()["outputs"] if output["name"] == name), {})

        monitors = []
        for name, (mode, transform, scale, x, y) in layout.items():
            monitors.extend(("--output", name, "--custom-mode", mode, "--transform", transform,
                             "--scale", scale, "--pos", f"{x},{y}"))
        run("wlr-randr", *monitors)
        chrome_log = directory / "chrome.log"
        shell = stack.enter_context(process([sys.executable, "-B", lib / "desktop_chrome.py"],
                                             dict(env, WAYLAND_DEBUG="client"), chrome_log))

        def verify_native_panels():
            panels = {}
            for name in layout:
                def process_id():
                    while GLib.MainContext.default().iteration(False):
                        pass
                    app = panel_app(name)
                    return app.get_process_id() if app else None
                pid = wait_for(process_id, f"accessible native panel on {name}", shell)
                proc = Path("/proc") / str(pid)
                executable = proc / "exe"
                argv = (proc / "cmdline").read_bytes().split(b"\0")[:-1]
                assert executable.samefile(lib / "mainline-shell") and argv[-2:] == [b"--chrome", name.encode()], argv
                panels[name] = pid
            return panels

        (directory / "native-panels.json").write_text(json.dumps(verify_native_panels(), indent=2) + "\n")
        traces = {}
        for display, app in APPS.items():
            run(control, "focus-output", display)
            log = directory / (app + ".log")
            traces[app] = log
            stack.enter_context(process(["foot", "-o", "csd.preferred=client", "-o", "main.initial-window-size-pixels=420x220",
                                          "--title", app, "-a", app, "sleep", "210"], dict(env, WAYLAND_DEBUG="client"), log))
            wait_for(lambda: any(window["app"] == app and window["output"] == display for window in state()["windows"]),
                     "real Foot app on " + display, compositor)
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def park_pointer(display):
            rect = output(display)["rect"]
            active = [head["rect"] for head in state()["outputs"] if head.get("active")]
            width = max(r["x"] + r["width"] for r in active)
            height = max(r["y"] + r["height"] for r in active)
            x, y = rect["x"] + rect["width"] // 2, rect["y"] + rect["height"] // 2
            pointer.send(f"move {x} {y} {width} {height}")

        def key(code, mods=0):
            for token in (f"m {mods} 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(token + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"

        def app_window(app):
            return next((window for window in state()["windows"] if window["app"] == app), {})

        def active_app():
            return next((window for window in state()["windows"] if window["focused"]), {})

        def cutouts(label, displays):
            (directory / (label + ".json")).write_text(json.dumps(state(), indent=2) + "\n")
            frames = {}
            for display in displays:
                path = directory / f"{label}-{display}.png"
                run("grim", "-o", display, path)
                with Image.open(path) as frame:
                    frames[display] = frame.convert("RGB")
            return frames

        def pixel_change(a, b):
            delta = ImageChops.difference(a, b)
            red, green, blue = delta.split()
            peaks = ImageChops.lighter(ImageChops.lighter(red, green), blue)
            return sum(peaks.histogram()[12:])

        def popup_changes(before, after):
            changes = {}
            for display, frame in after.items():
                # The dock may settle overflow arrows and the clock may tick
                # between captures. Measure popup ownership in the work area.
                head = output(display)
                scale = frame.height / head["rect"]["height"]
                # the panel and its 4-pixel gap to the edge; the right display keeps the default 42
                top = (PANEL_HEIGHT if display == CENTER else 42) + PANEL_GAP
                bottom = 42 if display == CENTER else 94
                area = (0, round(top * scale), frame.width, frame.height - round(bottom * scale))
                changes[display] = pixel_change(before[display].crop(area), frame.crop(area))
            return changes

        def key_trace(code):
            return re.compile(rb"wl_keyboard[@#]\d+\.key\(\d+, \d+, " + str(code).encode() + rb", 1\)")

        def contains_key(path, offset, match):
            with path.open("rb") as trace:
                trace.seek(offset)
                return bool(match.search(trace.read()))

        def sent_to_current(code):
            owner = wait_for(active_app, "focused real Foot client after hotplug", compositor)
            before = {app: path.stat().st_size for app, path in traces.items()}
            match = key_trace(code)
            key(code)
            wait_for(lambda: contains_key(traces[owner["app"]], before[owner["app"]], match),
                     "current app receives real Wayland key " + str(code), compositor, timeout=4)
            assert all(app == owner["app"] or not contains_key(path, before[app], match)
                       for app, path in traces.items())
            return owner

        central = app_window(APPS[CENTER])
        run(control, "window", str(central["id"]), "focus")
        run(control, "window", str(central["id"]), "maximize")
        head = output(CENTER)["rect"]
        top = PANEL_HEIGHT + PANEL_GAP
        # Gesture dock is transient and reserves no strip at the bottom.
        expected = {"x": head["x"], "y": head["y"] + top,
                    "width": head["width"], "height": head["height"] - top}
        (directory / "maximize-expected.json").write_text(json.dumps(expected, indent=2) + "\n")
        original = wait_for(lambda: view if (view := app_window(APPS[CENTER])).get("maximized")
                            and view["rect"] == expected else None,
                            "maximized rectangle reflects central profile", compositor)
        original_profile = json.loads(profile.read_text())
        (directory / "profile-before.json").write_text(json.dumps(original_profile, indent=2) + "\n")
        report = []
        cases = (("quick", "Quick settings", 25, 30), ("overview", "Window overview", 15, 31))
        for index, (popup, label, shortcut, plain_key) in enumerate(cases, start=1):
            run(control, "window", str(central["id"]), "focus")
            park_pointer(RIGHT)
            idle = cutouts(f"{index}-idle", (LEFT, CENTER, RIGHT))
            key(shortcut, 64)
            wait_for(lambda: find(label, Atspi.Role.FRAME, CENTER), popup + " on invoking output", shell)
            time.sleep(.2)
            opened = cutouts(f"{index}-{popup}-before-loss", (LEFT, CENTER, RIGHT))
            changes = popup_changes(idle, opened)
            assert changes[CENTER] > 3000 and changes[LEFT] < 1000 and changes[RIGHT] < 1000, changes
            # Releases with a persistent Updates control in the Dock must
            # leave that namesake visible when the Quick settings frame closes.
            had_dock_updates = popup == "quick" and dock_updates() is not None
            trace_offsets = {app: path.stat().st_size for app, path in traces.items()}
            chrome_offset = chrome_log.stat().st_size
            run("wlr-randr", "--output", CENTER, "--off")
            # Inject the first key before polling for compositor or renderer state.
            acknowledged = time.monotonic()
            key(plain_key)
            elapsed = (time.monotonic() - acknowledged) * 1000
            wait_for(lambda: output(CENTER).get("active") is False, "center output removed from layout", compositor)
            try:
                wait_for(lambda: not find(label, Atspi.Role.FRAME), "old popup removed from the accessibility tree",
                         shell, timeout=4)
                owner = wait_for(active_app, "focused app after the immediate key", compositor)
                match = key_trace(plain_key)

                def delivery():
                    foot = [app for app, path in traces.items() if contains_key(path, trace_offsets[app], match)]
                    chrome = contains_key(chrome_log, chrome_offset, match)
                    return (foot, chrome) if foot or chrome else None

                recipients, chrome_received = wait_for(delivery, "first key received after output disable", compositor, timeout=4)
                evidence = {"popup": popup, "key_roundtrip_ms_after_disable": elapsed,
                            "expected": owner["app"], "foot_recipients": recipients, "chrome_received": chrome_received}
                if had_dock_updates:
                    wait_for(dock_updates, "Updates remains visible in the surviving Dock", shell)
                    evidence["surviving_dock_updates"] = LEFT
                (directory / f"{index}-immediate-key.json").write_text(json.dumps(evidence, indent=2) + "\n")
                assert recipients == [owner["app"]] and not chrome_received, evidence
            finally:
                absent = cutouts(f"{index}-after-loss", (LEFT, RIGHT))
            assert owner["output"] != CENTER and owner["output"] in absent, owner
            park_pointer(LEFT if owner["output"] == RIGHT else RIGHT)
            key(15, 64)
            wait_for(lambda: find("Window overview", Atspi.Role.FRAME, owner["output"]), "new overview on surviving keyboard output", shell)
            time.sleep(.2)
            overview = cutouts(f"{index}-surviving-overview", (LEFT, RIGHT))
            survivor_changes = popup_changes(absent, overview)
            assert survivor_changes[owner["output"]] > 3000, (owner, survivor_changes)
            key(1)
            wait_for(lambda: not find("Window overview", Atspi.Role.FRAME), "Escape releases surviving overview", shell)
            assert sent_to_current(32 + index)["id"] == owner["id"]
            run("wlr-randr", "--output", CENTER, "--on", "--custom-mode", center_mode, "--transform", center_transform,
                "--scale", center_scale, "--pos", f"4800,{center_y}")
            wait_for(lambda: output(CENTER).get("rect", {}) == head, "position restored from bound profile", compositor)
            restored = wait_for(lambda: win if (win := app_window(APPS[CENTER]))["output"] == CENTER
                                and win["rect"] == original["rect"] else None,
                                "same window and central panel work area restored", compositor, timeout=8)
            cutouts(f"{index}-restored", (LEFT, CENTER, RIGHT))
            current_profile = json.loads(profile.read_text())
            (directory / f"{index}-profile-after.json").write_text(json.dumps(current_profile, indent=2) + "\n")
            assert restored["id"] == central["id"]
            assert current_profile["panels"] == original_profile["panels"]
            assert current_profile["displays"] == original_profile["displays"]
            assert not find(label, Atspi.Role.FRAME)
            report.append({"removed_popup": popup, "opening_frame_changes": changes, "key_received_by": owner,
                           "new_overview_frame_changes": survivor_changes, "restored_window": restored,
                           "native_panels": verify_native_panels()})
            (directory / "receipt.json").write_text(json.dumps(report, indent=2) + "\n")

        run(control, "window", str(central["id"]), "focus")
        key(25, 64)
        wait_for(lambda: find("Quick settings", Atspi.Role.FRAME, CENTER), "Quick opens again on center", shell)
        chrome_offset = chrome_log.stat().st_size
        trace_offsets = {app: path.stat().st_size for app, path in traces.items()}
        run("wlr-randr", "--output", LEFT, "--off")
        key(34)
        match = key_trace(34)
        wait_for(lambda: contains_key(chrome_log, chrome_offset, match),
                 "Quick on surviving output still owns keyboard", shell)
        assert all(not contains_key(path, trace_offsets[app], match) for app, path in traces.items())
        wait_for(lambda: find("Quick settings", Atspi.Role.FRAME, CENTER),
                 "Quick remains accessible after the unrelated output is removed", shell)
        cutouts("3-unrelated-output-removed", (CENTER, RIGHT))
        key(1)
        wait_for(lambda: not find("Quick settings", Atspi.Role.FRAME), "Escape dismisses surviving Quick", shell)
        owner = sent_to_current(35)
        (directory / "3-unrelated-key.json").write_text(json.dumps({
            "removed_output": LEFT, "surviving_popup_output": CENTER, "key_34_received_by": "Quick settings",
            "key_35_received_by": owner["app"],
        }, indent=2) + "\n")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--owner-layout", action="store_true", help="use the three-output portrait/QHD/portrait layout")
    args = parser.parse_args()
    run_test(args.stage.resolve(), args.artifacts.resolve(), OWNER_LAYOUT if args.owner_layout else MIXED_LAYOUT)
