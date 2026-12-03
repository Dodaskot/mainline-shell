#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify the dock outline and input on a private native Wayland desktop."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import select
import socket
import subprocess
import sys
import tempfile
import threading
import time

from PIL import Image, ImageChops

from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import ROOT, VirtualPointer, wait_for


def probe(path):
    sys.path.insert(0, str(ROOT / "shell/session"))
    from desktop_chrome import Desktop, Gdk, GLib, Gtk, Layer

    desktop = Desktop()
    types = {name: getattr(Gdk.EventType, "TOUCH_" + name.upper())
             for name in ("begin", "update", "end", "cancel")}
    with socket.socket(socket.AF_UNIX) as listener:
        listener.bind(str(path))
        listener.listen(1)

        def listen(*_):
            peer, _ = listener.accept()
            with peer:
                try:
                    action, *args = json.loads(peer.recv(4096))
                    bar = next(iter(desktop.bars.values()))
                    if action == "touch":
                        kind, lift = args
                        event = Gdk.Event.new(types[kind])
                        event.touch.window = bar.edge.get_window()
                        event.touch.x, event.touch.y = 70, 10 - lift
                        assert bar.edge.emit("touch-event", event)
                    elif action == "save-dock-mode":
                        bar.open("editor")
                        bar.edit_widgets["dock_mode"].set_active_id(args[0])
                        bar.apply_editor()
                        bar.dismiss(immediate=True)
                    elif action == "rotate":
                        bar.open("editor")
                        bar.rotation.set_active_id(args[0])
                        bar.apply_rotation()
                        bar.dismiss(immediate=True)
                    elif action == "scroll-back":
                        bar.before.clicked()
                    elif action == "scroll-forward":
                        bar.after.clicked()
                    elif action == "pin-fixtures":
                        desktop.profiles.write(pins=args)
                        bar.fill_dock()
                    popup = bar.popup
                    button = None
                    if popup and bar.popup_kind == "dock" and popup.get_mapped():
                        x, y = bar.popup_focus.translate_coordinates(popup, 0, 0)
                        width, height = popup.get_size()
                        button = [(bar.output["rect"]["width"] - width) // 2 + x + 12,
                                  bar.output["rect"]["height"] - height + y + 12]
                    result = {"kind": bar.popup_kind, "preview": bar.popup_preview,
                              "progress": bar.dock_progress, "moving": bool(bar.dock_motion),
                              "holding": bool(bar.gesture_source), "button": button,
                              "exclusive_strip": Layer.get_exclusive_zone(bar.handle),
                              "fixed_dock": bar.fixed_dock,
                              "fixed_buttons": len(bar.dock_flow.get_children()) if bar.fixed_dock else None,
                              "fixed_overflow": (bar.adjust.get_upper() - bar.adjust.get_page_size()
                                                 if bar.fixed_dock else None),
                              "input": getattr(popup, "accept_input", False),
                              "keyboard": popup.has_toplevel_focus() if popup else False,
                              "fullscreen": bar.fullscreen, "duration": desktop.duration(bar),
                              "output_size": [bar.output["rect"][key] for key in ("width", "height")],
                              "handle_size": [bar.handle.get_allocated_width(), bar.handle.get_allocated_height()],
                              "mapped": [bar.top.get_mapped(), bar.handle.get_mapped()],
                              "window_cards": len(bar.cards.get_children()) if bar.popup_kind == "overview" else None,
                              "windows": len(desktop.windows)}
                    if bar.fixed_dock or bar.popup_kind == "dock":
                        offset, span = bar.adjust.get_value(), bar.adjust.get_page_size()
                        items = []
                        for item in bar.dock_flow.get_children():
                            point = item.translate_coordinates(bar.dock_flow, 0, 0)
                            if point is None:
                                continue
                            x, _ = point
                            active = item.get_child().get_children()[-1].get_style_context().has_class("ml-active")
                            items.append({"key": item.dock_key, "active": active,
                                          "visible": x >= offset - 1 and x + item.get_allocated_width() <= offset + span + 1})
                        result.update(dock_items=items, dock_offset=offset,
                                      dock_width=bar.dock_body.get_allocated_width(),
                                      dock_overflow=bar.adjust.get_upper() - span,
                                      dock_arrows=[bar.before.get_visible(), bar.after.get_visible()])
                except Exception as error:
                    result = {"error": repr(error)}
                peer.sendall(json.dumps(result).encode())
            return GLib.SOURCE_CONTINUE

        GLib.io_add_watch(listener, GLib.PRIORITY_DEFAULT, GLib.IO_IN, listen)
        Gtk.main()


def exercise(artifacts, compositor, control):
    with tempfile.TemporaryDirectory(prefix="mainline-dock-") as directory, ExitStack() as stack:
        runtime = Path(directory)
        settings = runtime / "config/mainline-shell"
        settings.mkdir(parents=True, mode=0o700)
        preferences = settings / "settings.json"
        preferences.write_text('{"theme":"graphite","language":0,"animation":3}')
        (settings / "desktop.json").write_text('{"panel_defaults":{"motion_ms":380,"dock_mode":"gesture"}}')
        fixtures = [f"org.mainline.DockOverflow{i:02d}" for i in range(16)]
        applications = runtime / "data/applications"
        applications.mkdir(parents=True)
        for app in fixtures:
            (applications / (app + ".desktop")).write_text(
                f"[Desktop Entry]\nType=Application\nName={app}\nExec=foot -a {app}\n")
        share = runtime / "share"
        share.mkdir()
        for resource in ("mime", "icons", "glib-2.0", "glycin-loaders"):
            system = Path("/usr/share") / resource
            if system.exists():
                (share / resource).symlink_to(system)
        env = dict(os.environ, HOME=directory, XDG_RUNTIME_DIR=directory, GDK_BACKEND="wayland",
                   XDG_CONFIG_HOME=str(settings.parent), XDG_DATA_HOME=str(runtime / "data"),
                   XDG_DATA_DIRS=str(share), XDG_CACHE_HOME=str(runtime / "cache"),
                   DBUS_SESSION_BUS_ADDRESS=f"unix:path={runtime}/absent",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system",
                   MAINLINE_SHELL_LIBDIR=str(control.parent), MAINLINE_SHELL_DIRECT="1",
                   WLR_HEADLESS_OUTPUTS="1", NO_AT_BRIDGE="1", GTK_USE_PORTAL="0", GIO_USE_VFS="local")
        for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK", "I3SOCK",
                    "MAINLINE_SHELL_SESSION_PROFILE", "DBUS_STARTER_ADDRESS"):
            env.pop(key, None)
        display = stack.enter_context(process([compositor, "--headless-test"], env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*") if path.is_socket()), None),
                                          "native Wayland socket", display)
        endpoint = runtime / "probe"
        ui = stack.enter_context(process([sys.executable, "-B", __file__, "--probe", endpoint],
                                         env, artifacts / "chrome.log"))
        wait_for(endpoint.exists, "live GTK layer fixture", ui)
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ready"

        def query(*args):
            with socket.socket(socket.AF_UNIX) as peer:
                peer.settimeout(4)
                peer.connect(str(endpoint))
                peer.sendall(json.dumps(args or ("state",)).encode())
                reply = json.load(peer.makefile())
            assert "error" not in reply, reply
            return reply

        def until(predicate, description):
            snapshot = None

            def poll():
                nonlocal snapshot
                snapshot = query()
                return snapshot if predicate(snapshot) else None

            try:
                return wait_for(poll, description, ui)
            except RuntimeError as error:
                raise RuntimeError(f"{error}; last dock state: {snapshot}") from error

        def capture(name, depth=122):
            path = artifacts / (name + ".png")
            subprocess.run(["grim", "-l", "1", path], env=env, check=True, timeout=3)
            with Image.open(path) as source:
                image = source.convert("RGB")
                width, height = image.size
                strip = image.crop((0, height - depth, width, height))
                background = Image.new("RGB", strip.size, strip.getpixel((0, 0)))
                return ImageChops.difference(background, strip).getbbox()

        def width(name):
            left, _, right, _ = capture(name)
            return right - left

        def click(x, y):
            output_width, output_height = query()["output_size"]
            pointer.send(f"move {x} {y} {output_width} {output_height}")
            pointer.send("press")
            pointer.send("release")

        def escape():
            until(lambda item: item["keyboard"], "popup keyboard focus")
            for command in ("k 1 1", "k 1 0"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ok"

        time.sleep(.25)
        idle = width("01-strip")
        strip = query()["exclusive_strip"]
        assert idle == 144 and strip > 0
        idle_shape = capture("01-strip", strip)
        query("touch", "begin", 0)
        expanding = []
        for lift in (12, 24, 34):
            query("touch", "update", lift)
            time.sleep(.07)
            snapshot = query()
            assert snapshot["preview"] and not snapshot["input"] and not snapshot["moving"], snapshot
            expanding.append(width(f"02-lift-{lift}"))
        assert idle < expanding[0] < expanding[1] < expanding[2], (idle, expanding)
        query("touch", "update", 24)
        time.sleep(.07)
        reverse = width("03-reverse")
        assert reverse == expanding[1], reverse
        query("touch", "update", 0)
        query("touch", "end", 0)
        until(lambda item: not item["kind"], "cancel without treating a reversal as tap")
        assert width("04-cancelled") == idle

        query("touch", "begin", 0)
        query("touch", "update", 49)
        reached = until(lambda item: item["kind"] == "dock" and item["progress"] == 1, "full preview after hold")
        assert not reached["input"] and reached["button"]
        click(*reached["button"])
        assert query()["kind"] == "dock", "a preview accepted a real mouse click"
        query("touch", "end", 49)
        settled = until(lambda item: item["input"], "interactive dock after touch release")
        full = width("05-dock")
        assert expanding[-1] < full and abs(full - settled["dock_width"]) <= 2
        assert settled["exclusive_strip"] == strip and not settled["moving"]
        assert settled["dock_arrows"] == [False, False] and all(item["visible"] for item in settled["dock_items"])
        click(*settled["button"])
        until(lambda item: item["kind"] == "launcher", "revealed dock button accepts the pointer")
        escape()
        until(lambda item: not item["kind"], "Escape closes launcher")

        frames, errors = [], []
        stop = threading.Event()

        def record():
            try:
                while not stop.is_set():
                    stamp = time.monotonic_ns()
                    name = f"motion-{len(frames):03}"
                    frames.append({"time_ns": stamp, "width": width(name), "file": name + ".png"})
            except Exception as error:
                errors.append(repr(error))

        camera = threading.Thread(target=record)
        camera.start()
        try:
            time.sleep(.07)
            click(640, 708)
            until(lambda item: item["input"] and item["progress"] == 1, "mouse opens Dock")
            escape()
            until(lambda item: .15 < item["progress"] < .88, "an intermediate closing frame")
            retracting = width("06-retracting")
            assert idle < retracting < full, (idle, retracting, full)
            click(640, 708)
            until(lambda item: item["input"] and item["progress"] == 1, "a second click reverses the close")
            escape()
            until(lambda item: not item["kind"], "the animation returns to the strip")
            time.sleep(.07)
        finally:
            stop.set()
            camera.join(4)
        assert not errors and not camera.is_alive(), errors
        assert len({frame["width"] for frame in frames if idle < frame["width"] < full}) >= 4
        (artifacts / "frames.json").write_text(json.dumps(frames))

        preferences.write_text('{"theme":"graphite","language":0,"animation":5}')
        until(lambda item: not item["duration"], "Animations Off")
        query("touch", "begin", 0)
        query("touch", "update", 24)
        assert width("07-reduced-preview") == idle
        query("touch", "cancel", 24)
        click(640, 708)
        direct = until(lambda item: item["input"], "immediate dock with reduced motion")
        assert direct["progress"] == 1 and not direct["moving"]
        wait_for(lambda: width("08-reduced-open") == full, "presented reduced-motion dock", ui)
        escape()
        until(lambda item: not item["kind"], "immediate dismiss with reduced motion")

        def state():
            return json.loads(subprocess.check_output([control, "state"], env=env, timeout=3))

        def resize_output(width, height):
            subprocess.run(["wlr-randr", "--output", "HEADLESS-1", "--custom-mode", f"{width}x{height}@60Hz"],
                           env=env, check=True, timeout=4)
            until(lambda item: item["output_size"] == [width, height], f"{width}×{height} output")

        terminal = stack.enter_context(process(["foot", "-a", "org.mainline.DockFixture", "sh", "-c", "sleep 90"],
                                               env, artifacts / "terminal.log"))
        window = wait_for(lambda: next((item for item in state()["windows"]
                                       if item["app"] == "org.mainline.DockFixture"), None),
                          "real XDG fullscreen fixture", terminal)
        until(lambda item: item["windows"] == 1, "the native desktop lists the real XDG window")
        query("touch", "begin", 0)
        query("touch", "update", 120)
        overview = query()
        assert overview["kind"] == "overview" and overview["preview"] and overview["window_cards"] == 1
        assert not overview["input"] and not overview["holding"]
        query("touch", "end", 120)
        assert until(lambda item: item["input"], "fast release commits the real-window overview")["kind"] == "overview"
        escape()
        until(lambda item: not item["kind"], "close overview")
        action = [control, "window", str(window["id"]), "fullscreen"]
        subprocess.run(action, env=env, check=True, timeout=3)
        hidden = until(lambda item: item["fullscreen"], "fullscreen on the native output")
        assert hidden["mapped"] == [True, True] and hidden["exclusive_strip"] == strip
        time.sleep(.15)
        assert capture("09-fullscreen") is None
        click(640, 708)
        assert not query()["kind"], "the hidden native strip took input"
        subprocess.run(action, env=env, check=True, timeout=3)
        until(lambda item: not item["fullscreen"], "return from fullscreen")
        wait_for(lambda: capture("10-restored", strip) == idle_shape, "restored native strip pixels", ui)
        subprocess.run([control, "window", str(window["id"]), "close"], env=env, check=True, timeout=3)
        until(lambda item: item["windows"] == 0, "no running apps before measuring QHD dock growth")
        resize_output(2560, 1440)
        fixed = query("save-dock-mode", "always")
        assert fixed["fixed_dock"] and fixed["fixed_buttons"] >= 4
        assert fixed["exclusive_strip"] >= 68 and not fixed["kind"]
        saved = json.loads((settings / "desktop.json").read_text())
        assert next(iter(saved["panels"].values()))["dock_mode"] == "always"
        wait_for(lambda: (shape := capture("11-persistent-dock", fixed["exclusive_strip"]))
                 and shape[2] - shape[0] > 300, "presented permanent dock pixels", ui)
        def every_item_fits(item):
            return (item.get("dock_arrows") == [False, False] and item["dock_overflow"] <= 1
                    and item["dock_items"] and all(button["visible"] for button in item["dock_items"]))

        empty = until(every_item_fits, "all pinned buttons fit without arrows in the empty QHD dock")
        query("rotate", "180")
        until(lambda _: state()["outputs"][0]["transform"] == "180", "display rotation in native settings")
        saved = json.loads((settings / "desktop.json").read_text())
        assert next(iter(saved["displays"].values()))["transform"] == "180"
        query("rotate", "normal")
        until(lambda _: state()["outputs"][0]["transform"] == "normal", "restore native rotation")

        def open_app(app):
            stack.enter_context(process(["foot", "-a", app, "sh", "-c", "sleep 80"], env,
                                        artifacts / (app + ".log")))

        for app in fixtures[:2]:
            open_app(app)
        few = until(lambda item: item["windows"] == 2 and item.get("dock_width", 0) > empty["dock_width"]
                    and every_item_fits(item), "QHD dock grows for two running apps")
        capture("12-qhd-few", fixed["exclusive_strip"])
        fixture_keys = [app + ".desktop" for app in fixtures]
        query("pin-fixtures", *fixture_keys)
        for app in fixtures[2:]:
            open_app(app)
        many = until(lambda item: item["windows"] == 16 and item.get("dock_width", 0) > 1060
                     and every_item_fits(item), "all sixteen real clients fit on QHD")
        capture("13-qhd-many-all-fit", fixed["exclusive_strip"])
        exact_width = many["dock_width"] + 24
        resize_output(exact_width, 1080)
        until(every_item_fits, "exact fit does not need arrows")
        resize_output(exact_width - 8, 1080)
        until(lambda item: item.get("dock_arrows") == [True, True], "real overflow gets arrows")
        resize_output(exact_width, 1080)
        until(every_item_fits, "arrows disappear after returning to an exact fit")
        resize_output(704, 1024)
        overflow = until(lambda item: item["windows"] == 16 and item["fixed_overflow"] > 50 and
                         item["dock_arrows"] == [True, True] and
                         sum(dock_item["key"] in fixture_keys for dock_item in item["dock_items"]) == 16,
                         "16 distinct real clients overfill the narrow fixed dock")
        ordered = [item["key"] for item in overflow["dock_items"] if item["key"] in fixture_keys]
        real_windows = {item["app"] + ".desktop": item["id"]
                        for item in state()["windows"] if item["app"] in fixtures}

        def window_action(app, action):
            subprocess.run([control, "window", str(real_windows[app]), action], env=env, check=True, timeout=3)

        def active_visible(snapshot, app):
            return any(item["key"] == app and item["visible"] and item["active"] for item in snapshot["dock_items"])

        def reset_scroll():
            wait_for(lambda: query("scroll-back")["dock_offset"] < 2, "manual scroll to start", ui)

        window_action(ordered[0], "focus")
        until(lambda item: active_visible(item, ordered[0]), "first client active and visible")
        reset_scroll()
        assert not any(item["visible"] for item in query()["dock_items"] if item["key"] == ordered[-1])
        window_action(ordered[-1], "focus")
        revealed = until(lambda item: active_visible(item, ordered[-1]), "external activation reveals the last item")
        assert revealed["dock_offset"] > 0
        capture("14-active-dock-overflow", fixed["exclusive_strip"])

        reset_scroll()
        manual = query("scroll-forward")["dock_offset"]
        assert manual > 0
        window_action(ordered[1], "close")
        refreshed = until(lambda item: item["windows"] == 15 and
                          abs(item["dock_offset"] - manual) < 1 and
                          any(entry["key"] == ordered[-1] and entry["active"] for entry in item["dock_items"]),
                          "unrelated dock refresh preserves the manual offset and active client")
        assert not active_visible(refreshed, ordered[-1]), refreshed
        assert not query("save-dock-mode", "gesture")["fixed_dock"]
        until(lambda item: item["handle_size"] == [idle, strip], "narrow gesture strip allocated")
        click(352, 1012)
        narrow_gesture = until(lambda item: item["kind"] == "dock" and item["input"] and
                               item.get("dock_arrows") == [True, True], "narrow gesture dock shows real overflow")
        assert narrow_gesture["exclusive_strip"] == strip
        capture("15-narrow-gesture-overflow")
        resize_output(2560, 1440)
        wide_gesture = until(lambda item: item["kind"] == "dock" and every_item_fits(item),
                             "open gesture dock expands and frees the arrows on QHD")
        capture("16-qhd-gesture-all-fit")
        query("pin-fixtures")
        for app in ordered[2:-1]:
            window_action(app, "close")
        few_gesture = until(lambda item: item["windows"] == 2 and every_item_fits(item)
                            and item["dock_width"] < wide_gesture["dock_width"], "open gesture dock shrinks as apps close")
        capture("17-qhd-gesture-few")
        for app in (ordered[0], ordered[-1]):
            window_action(app, "close")
        empty_gesture = until(lambda item: item["windows"] == 0 and every_item_fits(item)
                              and item["dock_width"] < few_gesture["dock_width"], "empty gesture dock fits its controls")
        capture("18-qhd-gesture-empty")
        result = {"strip_width": idle, "expanding_widths": expanding, "reversed_width": reverse,
                  "dock_width": full, "retracting_width": retracting, "exclusive_strip": strip,
                  "mouse_motion_frames": len(frames), "motion_duration_ms": 380, "fast_overview_real_windows": 1,
                  "fixture": "real native GTK/Wayland and virtual pointer/keyboard; synthetic GDK touch",
                  "reduced_motion": True, "fullscreen_mapped_visual_and_input_suppressed": True,
                  "persistent_mode": True, "rotation_applied_and_saved": True,
                  "overflow_windows": 16, "active_dock_scroll": revealed["dock_offset"], "manual_scroll_preserved": True,
                  "qhd_fixed_widths_zero_few_many": [item["dock_width"] for item in (empty, few, many)],
                  "exact_fit_output_width": exact_width, "exact_fit_arrows_hidden": True,
                  "gesture_widths_narrow_qhd": [item["dock_width"] for item in (narrow_gesture, wide_gesture)],
                  "gesture_qhd_widths_zero_few_many": [item["dock_width"]
                                                       for item in (empty_gesture, few_gesture, wide_gesture)]}
        (artifacts / "receipt.json").write_text(json.dumps(result, indent=2) + "\n")
        print(json.dumps(result))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--probe", type=Path)
    parser.add_argument("--artifacts", type=Path)
    parser.add_argument("--compositor", type=Path, default=ROOT / "compositor/mainline-compositor")
    parser.add_argument("--control", type=Path, default=ROOT / "compositor/mainline-desktop-control")
    args = parser.parse_args()
    if args.probe:
        probe(args.probe)
    elif args.artifacts:
        args.artifacts.mkdir(parents=True, exist_ok=True)
        exercise(args.artifacts, args.compositor.resolve(), args.control.resolve())
    else:
        parser.error("--artifacts is required")
