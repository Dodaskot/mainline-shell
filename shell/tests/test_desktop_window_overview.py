#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive a real SSD window through the native overview's keyboard and AT-SPI actions."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import select
import signal
import subprocess
import sys
import time

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import ROOT, VirtualPointer, wait_for

sys.path.insert(0, str(ROOT / "shell/session"))
from desktop_native_bindings import NativeImporter, apply_native


TITLE = "Foot Overview Controls"
APP = "mainline.test.overview-ssd"


def exercise(artifacts, stage):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    if stage is None:
        from run_desktop_preview import source_desktop_stage
        stage = source_desktop_stage(runtime)
    lib = stage / "lib/mainline-shell"
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    settings.mkdir(parents=True, mode=0o700)
    (settings / "settings.json").write_text('{"theme":"graphite","language":0,"animation":"off"}')
    panel, bottom, caption = 46, 28, 38
    top = panel + 4  # the top panel floats 4 below the output edge and reserves that gap too
    (settings / "desktop.json").write_text(json.dumps({"panel_defaults": {
        "height": panel, "handle": bottom, "dock_mode": "gesture"}}))
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
               WLR_HEADLESS_OUTPUTS="2", GDK_BACKEND="wayland", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    root = Atspi.get_desktop(0)
    with ExitStack() as stack:
        args = [lib / "mainline-compositor", "--headless-test", "--", lib / "native-session-start"]
        server = stack.enter_context(process(args, env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland socket", server)
        os.environ["WAYLAND_DISPLAY"] = env["WAYLAND_DISPLAY"]
        control = lib / "mainline-desktop-control"

        def command(*args):
            return subprocess.check_output(args, env=env, timeout=4)

        primary, secondary = "HEADLESS-2", "HEADLESS-1"
        command("wlr-randr", "--output", primary, "--custom-mode", "1281x800@60Hz", "--scale", "1", "--pos", "0,0",
                "--output", secondary, "--custom-mode", "2560x1600@60Hz", "--scale", "2", "--pos", "1281,0")
        command(control, "focus-output", primary)
        foot_trace = artifacts / "foot.log"

        def foot(app, title, log, preferred="server"):
            stack.enter_context(process(["foot", "-o", f"csd.preferred={preferred}", "-o", "main.initial-window-size-pixels=640x380",
                                         "--title", title, "--app-id", app, "/usr/bin/sleep", "300"],
                                        dict(env, WAYLAND_DEBUG="client"), log))

        foot(APP, TITLE, foot_trace)
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ready"
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def item(name, focused=False):
            while GLib.MainContext.default().iteration(False):
                pass

            def visit(node):
                try:
                    node.clear_cache()
                    if node.get_name() == name and (not focused or node.get_state_set().contains(Atspi.StateType.FOCUSED)):
                        return node
                    for i in range(node.get_child_count()):
                        child = node.get_child_at_index(i)
                        if child and (match := visit(child)):
                            return match
                except GLib.Error:
                    return None

            root.clear_cache()
            for i in range(root.get_child_count()):
                app = root.get_child_at_index(i)
                if app and (match := visit(app)):
                    return match

        def state():
            return json.loads(command(control, "state"))

        def window(app=APP):
            return next((entry for entry in state()["windows"] if entry["app"] == app), None)

        def key(code, mods=0):
            for command in (f"m {mods} 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ok"

        def has_focus(name):
            return item(name, focused=True)

        def tab_to(name, mods=0):
            for _ in range(14):
                if has_focus(name):
                    return
                key(15, mods)
                time.sleep(.045)
            raise AssertionError(f"Tab didn't focus {name}")

        def activate(name, role=Atspi.Role.PUSH_BUTTON):
            widget = wait_for(lambda: item(name), name, server)
            assert widget.get_role() == role, (name, widget.get_role_name())
            actions = widget.get_action_iface()
            assert actions and actions.get_n_actions() and actions.do_action(0), name

        def capture(name, output=primary):
            command("grim", "-o", output, artifacts / f"{name}.png")

        wait_for(window, TITLE, server)
        wait_for(lambda: item("Open dock"), "desktop chrome accessibility registration", server)
        assert ".configure(2)" in "".join(line for line in foot_trace.read_text().splitlines()
                                         if "zxdg_toplevel_decoration_v1" in line)

        def overview():
            key(15, 64)  # Super+Tab
            wait_for(lambda: item("Window overview"), "overview accessible frame", server)
            wait_for(lambda: has_focus("All displays"), "overview initial keyboard focus", server)

        overview()
        tab_to(f"Focus {TITLE}")
        key(68, 1)  # Shift+F10 opens the card's action menu.
        wait_for(lambda: (entry := item("Activate")) and entry.get_role() == Atspi.Role.MENU_ITEM,
                 "keyboard opens overview card actions", server)
        capture("overview-context-menu")
        key(1)
        wait_for(lambda: has_focus(f"Focus {TITLE}"), "closing card actions restores focus", server)
        maximize = f"Maximize {TITLE}"
        resize = f"Restore size of {TITLE}"
        restore = f"Restore {TITLE}"
        minimize = f"Minimize {TITLE}"
        close = f"Close {TITLE}"
        tab_to(maximize)
        capture("overview-keyboard-focus")
        key(57)  # Space activates the focused overview button.
        wait_for(lambda: window()["maximized"] and has_focus(resize), "maximize and preserved focus", server)
        capture("overview-maximized")
        activate(resize)
        wait_for(lambda: not window()["maximized"] and has_focus(maximize), "restore size via AT-SPI", server)
        tab_to(minimize, mods=1)  # Shift+Tab
        key(28)
        wait_for(lambda: window()["hidden"] and has_focus(restore), "minimize and focus the restore action", server)
        capture("overview-minimized")
        key(28)
        wait_for(lambda: window()["focused"] and not window()["hidden"] and not item(restore),
                 "restore and transfer keyboard focus to the application", server)
        overview()
        tab_to(close)
        activate(close)
        wait_for(lambda: not window() and has_focus("All displays"),
                 "close the actual window and keep overview keyboard focus", server)
        key(1)

        left, right = APP + ".left", APP + ".right"
        foot(left, "Left Terminal", artifacts / "snap-left-client.log")
        initial_left = wait_for(lambda: window(left), "first snap client", server)
        outputs = {output["name"]: output for output in state()["outputs"]}
        primary_area = outputs[primary]["rect"]
        secondary_area = outputs[secondary]["rect"]
        assert outputs[primary]["scale"] == 1 and outputs[secondary]["scale"] == 2, outputs
        layout_width = secondary_area["x"] + secondary_area["width"]
        layout_height = max(primary_area["height"], secondary_area["height"])

        def pointer_move(x, y):
            pointer.send(f"move {x} {y} {layout_width} {layout_height}")

        def snap_rect(area, side):
            split = area["width"] // 2
            return dict(x=area["x"] + (split if side == "right" else 0), y=area["y"] + top + caption,
                        width=area["width"] - split if side == "right" else split,
                        height=area["height"] - top - bottom - caption)

        def tiled(app, output, side):
            expected = snap_rect(outputs[output]["rect"], side)

            def poll():
                client = window(app)
                return (client if client and client["output"] == output and client["snap"] == side and
                        not client["fullscreen"] and not client["maximized"] and client["rect"] == expected else None)

            return wait_for(poll, f"{side} half of {output}, expected {expected}", server, timeout=8)

        overview()
        snap_button = wait_for(lambda: item("Snap left Left Terminal"), "visible snap button", server)
        box = snap_button.get_extents(Atspi.CoordType.WINDOW)
        frame = item("Window overview").get_extents(Atspi.CoordType.WINDOW)
        capture("snap-overview-actions")
        pointer_move((primary_area["width"] - frame.width) // 2 + box.x + box.width // 2,
                     primary_area["height"] - bottom - 8 - frame.height + box.y + box.height // 2)
        pointer.send("press")
        pointer.send("release")
        left_rect = tiled(left, primary, "left")["rect"]
        key(1)

        foot(right, "Right Terminal", artifacts / "snap-right-client.log")
        initial_right = wait_for(lambda: (client := window(right)) and client["focused"] and client,
                                 "focused second snap client", server)
        key(106, 64)  # Super+Right
        right_rect = tiled(right, primary, "right")["rect"]
        assert left_rect["x"] + left_rect["width"] == right_rect["x"]
        assert right_rect["x"] + right_rect["width"] == primary_area["width"]
        capture("snap-two-columns-100-percent")

        def manage(action, *args):
            command(control, "window", str(initial_right["id"]), action, *args)

        def floating_size(client):
            # Foot rounds a floating window to its character grid after a DPI change.
            return not client["snap"] and all(abs(client["rect"][dimension] - initial_right["rect"][dimension]) <= 18
                                              for dimension in ("width", "height"))

        manage("move", secondary)
        scaled_rect = tiled(right, secondary, "right")["rect"]
        capture("snap-right-200-percent", secondary)
        manage("fullscreen")
        wait_for(lambda: (client := window(right))["fullscreen"] and client["snap"] == "right" and
                 client["rect"] == secondary_area, "fullscreen keeps snap side for restore", server)
        manage("fullscreen")
        tiled(right, secondary, "right")
        manage("maximize")
        wait_for(lambda: (client := window(right))["maximized"] and client["snap"] == "right" and
                 client["rect"]["width"] == secondary_area["width"], "maximized on the scaled work area", server)
        manage("maximize")
        tiled(right, secondary, "right")
        command("wlr-randr", "--output", secondary, "--off")
        tiled(right, primary, "right")
        command("wlr-randr", "--output", secondary, "--on", "--custom-mode", "2560x1600@60Hz",
                "--scale", "2", "--pos", "1281,0")
        tiled(right, secondary, "right")

        profile = NativeImporter().from_text("bindsym Mod4+Left nop\n"
                                             "bindsym --no-repeat Mod4+F7 mainline snap left\n"
                                             "bindsym --no-repeat Mod4+F8 mainline snap restore\n")
        assert not profile.diagnostics, profile.diagnostics
        apply_native(control, profile)
        key(105, 64)  # Imported chord keeps precedence over the built-in Super+Left.
        assert window(right)["snap"] == "right"
        key(65, 64)  # Super+F7
        tiled(right, secondary, "left")
        key(66, 64)  # Super+F8
        floating = wait_for(lambda: (client := window(right)) and floating_size(client) and client,
                            "custom restore returns to pre-snap size", server)["rect"]
        saved = initial_right["rect"]
        trace = (artifacts / "snap-right-client.log").read_text()
        assert f".configure({saved['width']}, {saved['height']}, array[4])" in trace, trace[-2400:]
        capture("snap-restored-200-percent", secondary)
        key(106, 64)
        tiled(right, secondary, "right")
        key(108, 64)  # Super+Down
        wait_for(lambda: window(right)["snap"] == "", "built-in keyboard restore", server)

        key(106, 64)
        tiled(right, secondary, "right")
        pointer_move(scaled_rect["x"] + 150, scaled_rect["y"] - caption // 2)
        pointer.send("press")
        pointer.send("release")
        assert window(right)["snap"] == "right"
        pointer.send("press")
        pointer_move(600, 300)
        pointer.send("release")
        wait_for(lambda: (client := window(right))["output"] == primary and floating_size(client),
                 "caption drag restores and moves", server)
        assert window(left)["id"] == initial_left["id"] and window(left)["rect"] == left_rect
        result = {"left": left_rect, "right": right_rect, "scaled": scaled_rect, "restored": floating,
                  "pre_snap_size": [saved["width"], saved["height"]], "hotplug_returns_to_snap": True,
                  "scale": [1, 2], "fullscreen_and_maximize_return_to_snap": True,
                  "profile_shortcut_precedence": True, "caption_drag_restores": True}
        (artifacts / "snap-receipt.json").write_text(json.dumps(result, indent=2) + "\n")
        print("PASS real SSD overview controls, pointer snap, keyboard snap and restore, 100%/200% outputs, fullscreen, maximize and drag")

        command("wlr-randr", "--output", primary, "--custom-mode", "2560x1440@60Hz", "--pos", "0,240",
                "--output", secondary, "--custom-mode", "3840x2160@60Hz", "--scale", "1.5",
                "--transform", "90", "--pos", "2560,0")
        outputs = {output["name"]: output for output in state()["outputs"]}
        portrait = outputs[secondary]["rect"]
        assert portrait == {"x": 2560, "y": 0, "width": 1440, "height": 2560}, outputs
        assert outputs[secondary]["scale"] == 1.5 and outputs[primary]["rect"]["width"] == 2560
        layout_width, layout_height = portrait["x"] + portrait["width"], portrait["height"]
        manage("move", secondary)
        manage("focus")
        wait_for(lambda: window(right)["output"] == secondary, "right client on portrait 4K output", server)
        time.sleep(.25)

        def menu_from_shortcut(code=57, mods=8, title="Right Terminal"):
            key(code, mods)
            wait_for(lambda: item("Window actions") and has_focus(f"Minimize {title}"), "focused window actions", server)

        menu_from_shortcut()
        capture("window-menu-alt-space-4k", secondary)
        key(108)  # Down selects Maximize.
        wait_for(lambda: has_focus("Maximize Right Terminal"), "menu arrow focus", server)
        time.sleep(.20)
        capture("window-menu-arrow-focus-4k", secondary)
        key(28)
        wait_for(lambda: window(right)["maximized"] and not item("Window actions"), "menu maximize and dismiss", server)
        menu_from_shortcut()
        activate("Restore size Right Terminal", Atspi.Role.MENU_ITEM)
        wait_for(lambda: not window(right)["maximized"] and not item("Window actions"), "menu AT-SPI restore", server)

        manage("fullscreen")
        wait_for(lambda: window(right)["fullscreen"], "right client fullscreen", server)
        time.sleep(.18)
        menu_from_shortcut()
        activate("Exit fullscreen Right Terminal", Atspi.Role.MENU_ITEM)
        wait_for(lambda: not window(right)["fullscreen"] and not item("Window actions"), "menu exits fullscreen", server)
        menu_from_shortcut()
        key(28)
        wait_for(lambda: window(right)["hidden"] and not item("Window actions"), "menu minimizes its target", server)
        manage("focus")
        wait_for(lambda: window(right)["focused"] and not window(right)["hidden"], "same client restored", server)

        menu_from_shortcut()
        key(1)
        wait_for(lambda: not item("Window actions"), "Escape closes window actions", server)
        right_log = artifacts / "snap-right-client.log"
        last_key = right_log.read_text().count(", 30, 1)")
        key(30)
        wait_for(lambda: right_log.read_text().count(", 30, 1)") > last_key, "keyboard back in the same Wayland window", server)

        profile = NativeImporter().from_text("bindsym Mod1+Space nop\nbindsym Mod4+F9 mainline window-menu\n")
        assert not profile.diagnostics, profile.diagnostics
        apply_native(control, profile)
        key(57, 8)
        time.sleep(.15)
        assert not item("Window actions")
        menu_from_shortcut(67, 64)  # Super+F9 overrides the default shortcut.
        key(1)
        wait_for(lambda: not item("Window actions"), "custom shortcut menu dismissed", server)

        client = window(right)["rect"]
        pointer_move(client["x"] + 45, client["y"] - caption // 2)
        pointer.send("right-press")
        pointer.send("right-release")
        wait_for(lambda: has_focus("Minimize Right Terminal"), "right-click real server caption", server)
        capture("window-menu-right-click-4k", secondary)
        activate("Close Right Terminal", Atspi.Role.MENU_ITEM)
        wait_for(lambda: not window(right) and not item("Window actions"), "menu closes only its target", server)
        assert window(left)["id"] == initial_left["id"]

        csd_app = APP + ".csd"
        csd_trace = artifacts / "window-menu-csd-client.log"
        # Queue the shortcut and new toplevel snapshot on their independent
        # sockets before the output renderer resumes. A busy frame can produce
        # the same ordering when a shortcut follows the first client commit.
        panel = item(f"Mainline Shell panel — {secondary}")
        renderer = panel.get_process_id()
        assert renderer > 0 and (Path(f"/proc/{renderer}/exe")).samefile(lib / "mainline-shell")
        os.kill(renderer, signal.SIGSTOP)
        try:
            foot(csd_app, "Client Decorated Terminal", csd_trace, preferred="client")
            wait_for(lambda: (entry := window(csd_app)) and entry["focused"], "client-decorated window", server)
            key(67, 64)
            time.sleep(.20)
        finally:
            os.kill(renderer, signal.SIGCONT)
        wait_for(lambda: has_focus("Minimize Client Decorated Terminal"),
                 "window menu awaits the newly mapped CSD client snapshot", server)
        assert ".configure(1)" in "".join(line for line in csd_trace.read_text().splitlines()
                                         if "zxdg_toplevel_decoration_v1" in line)
        activate("Close Client Decorated Terminal", Atspi.Role.MENU_ITEM)
        wait_for(lambda: not window(csd_app), "menu manages a CSD window", server)
        (artifacts / "window-menu-receipt.json").write_text(json.dumps({
            "outputs": outputs, "keyboard_maximize": True, "atspi_restore_and_close": True,
            "escape_returns_input_to_same_wayland_client": True, "profile_shortcut_precedence": True,
            "caption_context_menu": True, "fullscreen_exit_and_minimize": True, "client_decoration_preserved": True,
        }, indent=2) + "\n")
        print("PASS focused window actions, keyboard and AT-SPI, profile override and SSD right-click on rotated 4K")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.artifacts.resolve(), args.stage.resolve() if args.stage else None)
