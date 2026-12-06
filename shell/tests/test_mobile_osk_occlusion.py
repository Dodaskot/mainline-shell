#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check that the direct mobile OSK leaves a real fullscreen input field visible."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile

from PIL import Image, ImageChops

from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


def focused_client(state_file):
    import gi
    gi.require_version("Gtk", "3.0")
    gi.require_version("Gdk", "3.0")
    from gi.repository import Gdk, GLib, Gtk, Pango

    app = Gtk.Application(application_id="org.mainline.OcclusionFixture")

    def activate(application):
        window = Gtk.ApplicationWindow(application=application)
        window.set_title("Mobile synthetic bottom field")
        content = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        content.set_name("fixture")
        content.pack_start(Gtk.Label(label="Focused field near the bottom"), True, True, 0)
        entry = Gtk.Entry()
        entry.set_name("fixture-bottom-entry")
        entry.set_text("Retain this selection")
        content.pack_end(entry, False, False, 0)
        window.add(content)

        Gtk.Settings.get_default().set_property("gtk-cursor-blink", False)
        css = Gtk.CssProvider()
        css.load_from_data(b"#fixture { background: #102437; } #fixture label { color:#d5e0ef; } "
                           b"#fixture-bottom-entry { background:#ff5944; color:#102437; min-height:36px; "
                           b"caret-color:#29ff57; }")
        Gtk.StyleContext.add_provider_for_screen(Gdk.Screen.get_default(), css,
                                                 Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)

        def publish():
            position = entry.translate_coordinates(window, 0, 0)
            if position is None:
                return False
            offset_x, offset_y = entry.get_layout_offsets()
            byte_index = len(entry.get_text()[:entry.get_position()].encode("utf-8"))
            cursor, _ = entry.get_layout().get_cursor_pos(byte_index)
            payload = {"size": list(window.get_size()), "entry": [*position, entry.get_allocated_width(),
                       entry.get_allocated_height()], "focused": entry.is_focus(),
                       "has_keyboard_focus": entry.has_focus(), "window_active": window.is_active(),
                       "selection": list(entry.get_selection_bounds()), "text": entry.get_text(),
                       "caret": [position[0] + offset_x + cursor.x // Pango.SCALE,
                                 position[1] + offset_y + cursor.y // Pango.SCALE,
                                 max(1, cursor.height // Pango.SCALE)]}
            temporary = state_file.with_suffix(".tmp")
            temporary.write_text(json.dumps(payload))
            temporary.replace(state_file)
            return False

        window.connect("size-allocate", lambda *_: GLib.idle_add(publish))
        window.connect("notify::is-active", lambda *_: GLib.idle_add(publish))
        entry.connect("changed", lambda *_: GLib.idle_add(publish))
        entry.connect("notify::cursor-position", lambda *_: GLib.idle_add(publish))
        entry.connect("notify::has-focus", lambda *_: GLib.idle_add(publish))
        window.show_all()
        entry.grab_focus()
        entry.select_region(0, 6)
        GLib.idle_add(publish)

    app.connect("activate", activate)
    return app.run([sys.argv[0]])


def exercise(stage, control, result):
    with tempfile.TemporaryDirectory(prefix="ml-ime.") as directory, ExitStack() as stack:
        work = Path(directory)
        env = os.environ.copy()
        for name in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK", "DBUS_SESSION_BUS_ADDRESS"):
            env.pop(name, None)
        for name in ("HOME", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"):
            location = work / ("run" if name == "XDG_RUNTIME_DIR" else name.lower())
            location.mkdir(mode=0o700)
            env[name] = str(location)
        env.update(DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={work}/no-system-bus", GIO_USE_VFS="local",
                   MAINLINE_SHELL_LIBDIR=str(stage / "lib/mainline-shell"), MAINLINE_SHELL_MOBILE_SCALE="2",
                   LANG="C.UTF-8", LC_ALL="C.UTF-8", GDK_BACKEND="wayland")
        startup = stage / "bin/mainline-shell-mobile"
        modes = stage / "lib/mainline-shell/mainline-shell-output-modes"
        session = stack.enter_context(process([startup, "--headless-test"], env, result / "session.log"))
        runtime = Path(env["XDG_RUNTIME_DIR"])
        display = wait_for(lambda: next((path for path in runtime.glob("ml-mobile.*/wayland-*")
                                         if path.is_socket()), None), "private mobile Wayland display", session)
        env.update(XDG_RUNTIME_DIR=str(display.parent), WAYLAND_DISPLAY=display.name)
        endpoint = wait_for(lambda: next((display.parent / "mainline-shell").glob("mobile-*.sock"), None),
                            "private mobile control", session)
        state_file = work / "focused-client.json"

        def state():
            return json.loads(subprocess.check_output([control, "state"], env=env, timeout=3))

        def output():
            return state()["outputs"][0]

        def client():
            return json.loads(state_file.read_text()) if state_file.exists() else None

        def keyboard_or_logout(message):
            with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as sender:
                sender.connect(str(endpoint))
                sender.send(message)

        def configure(*args):
            subprocess.run([modes, *args], env=env, check=True, timeout=3, stdout=subprocess.DEVNULL)

        configure("--transform", output()["name"], "90")
        head = wait_for(lambda: output() if output()["transform"] == "90" else None,
                        "portrait output", session)
        fixture = stack.enter_context(process([sys.executable, "-B", __file__, "--client", state_file],
                                               env, result / "client.log"))
        wait_for(client, "focused client's first allocation", session)
        window = wait_for(lambda: next(iter(state()["windows"]), None), "native GTK client", session)
        assert window["maximized"] and not window["fullscreen"], window
        subprocess.run([control, "window", str(window["id"]), "fullscreen"], env=env, check=True, timeout=3)
        wait_for(lambda: state()["windows"][0]["fullscreen"], "fullscreen state", session)

        def capture(name, *, selection=True, fullscreen=True, require_caret=False):
            path = result / (name + ".png")

            def visible_entry():
                current = state()["windows"][0]
                current_client = client()
                head = output()
                scale = head["scale"]
                rect, bounds = current["rect"], head["rect"]
                if current_client["size"] != [rect["width"], rect["height"]]:
                    return None  # The latest Wayland configure is still in flight.
                x, y, width, height = current_client["entry"]
                cursor_x, cursor_y, cursor_height = current_client["caret"]
                assert x <= cursor_x < x + width and y <= cursor_y < cursor_y + cursor_height <= y + height
                left, top = rect["x"] - bounds["x"], rect["y"] - bounds["y"]
                assert 0 <= left + x < left + x + width <= bounds["width"]
                assert 0 <= top + y < top + y + height <= bounds["height"]
                subprocess.run(["grim", path], env=env, check=True, timeout=3)
                with Image.open(path) as image:
                    if image.size != (round(bounds["width"] * scale), round(bounds["height"] * scale)):
                        return None
                    frame = image.convert("RGB")
                    field = frame.crop(tuple(round(v * scale) for v in
                                             (left + x, top + y, left + x + width, top + y + height)))
                    caret = frame.crop(tuple(round(v * scale) for v in
                                             (left + max(x, cursor_x - 2), top + cursor_y,
                                              left + min(x + width, cursor_x + 3), top + cursor_y + cursor_height)))
                    pixels = sum(r > 220 and g < 120 and b < 115 for r, g, b in field.get_flattened_data())
                    cursor_pixels = sum(r < 95 and g > 200 and b < 135 for r, g, b in caret.get_flattened_data())
                    if pixels < field.width * field.height * .60:
                        return None
                    if require_caret and (not current_client["has_keyboard_focus"] or cursor_pixels < cursor_height):
                        return None
                return current, current_client, head, pixels, cursor_pixels

            target = f"{name} field and caret" if require_caret else f"{name} field"
            try:
                current, current_client, head, pixels, cursor_pixels = wait_for(visible_entry, target, session)
            except RuntimeError as error:
                subprocess.run(["grim", path], env=env, check=True, timeout=3)
                raise RuntimeError(f"{error}. GTK: {client()}. Compositor: {state()}") from error
            assert current["fullscreen"] == fullscreen and current["id"] == window["id"], (name, current)
            assert current_client["focused"], (name, current_client)
            if selection:
                assert current_client["text"] == "Retain this selection", current_client
                assert current_client["selection"] == [0, 6], current_client
            reserved_bottom = head["rect"]["height"] - (current["rect"]["y"] - head["rect"]["y"] + current["rect"]["height"])
            return {"output": head, "window": current, "client": current_client, "field_pixels": pixels,
                    "caret_pixels": cursor_pixels, "bottom_reserved_lp": reserved_bottom}

        before = capture("portrait-before-osk")
        keyboard_or_logout(b"keyboard-toggle")
        try:
            wait_for(lambda: client()["size"][1] < before["client"]["size"][1],
                     "fullscreen reserves keyboard", session)
        except RuntimeError as error:
            subprocess.run(["grim", result / "portrait-osk-timeout.png"], env=env, check=True, timeout=3)
            raise RuntimeError(f"{error}. Before: {before['client']}. Now: {client()}. Compositor: {state()}") from error
        portrait = capture("portrait-with-osk")
        assert portrait["bottom_reserved_lp"] > before["bottom_reserved_lp"]
        # The first number row has a bubble above the keyboard surface's
        # work area.  It must be visible without reserving any extra space
        # or stealing input from the external client's field when idle.
        pointer = VirtualPointer(work, env)
        stack.callback(pointer.close)
        pw, ph = (portrait["output"]["rect"][k] for k in ("width", "height"))
        scale = portrait["output"]["scale"]
        top = portrait["client"]["size"][1]
        keys = portrait["bottom_reserved_lp"] - before["bottom_reserved_lp"]
        px, py = pw*45//100, top + keys//6
        region = tuple(round(v*scale) for v in (px-60,max(0,top-120),px+60,top))
        def bubble_crop(name):
            path = result / (name+".png")
            subprocess.run(["grim", path], env=env, check=True, timeout=3)
            with Image.open(path) as frame:
                return frame.convert("RGB").crop(region)
        pointer.send(f"move {px} {py} {pw} {ph}")
        idle = bubble_crop("bubble-idle")
        pointer.send("press")
        def changed(name):
            diff = ImageChops.difference(idle,bubble_crop(name))
            return sum(max(pixel)>35 for pixel in diff.get_flattened_data())
        visible = wait_for(lambda: (n if (n:=changed("bubble-top-row")) > 900*scale*scale else None),
                           "unclipped top-row key bubble above the keyboard", session)
        assert client()["size"] == portrait["client"]["size"], "bubble changed app geometry"
        # Moving outside a pressed key cancels it. No digit replaces selection.
        pointer.send(f"move {px} {max(1,top-110)} {pw} {ph}")
        pointer.send("release")
        wait_for(lambda: changed("bubble-cancelled") < 100*scale*scale,
                 "transparent bubble area restored after cancel", session)
        assert client()["text"] == "Retain this selection" and client()["selection"] == [0,6]

        configure("--transform", head["name"], "270")
        wait_for(lambda: output()["transform"] == "270", "reverse portrait with keyboard", session)
        reverse = capture("portrait-270-with-osk")
        assert reverse["bottom_reserved_lp"] > before["bottom_reserved_lp"]
        configure("--transform", head["name"], "0")
        head = wait_for(lambda: output() if output()["transform"] == "normal" else None,
                        "landscape with visible keyboard", session)
        width, height = head["rect"]["width"], head["rect"]["height"]
        wait_for(lambda: client()["size"][0] == width and 100 <= height-client()["size"][1] <= height//2+12,
                 "rotated client allocation after the keyboard reflows", session)
        landscape = capture("landscape-with-osk")
        assert landscape["client"]["size"][1] < height, landscape

        configure("--scale", "1")
        large = wait_for(lambda: output() if output()["scale"] == 1 else None, "larger logical output", session)
        wait_for(lambda: client()["size"][0] == large["rect"]["width"], "scaled client allocation", session)
        scaled = capture("landscape-scale1-with-osk")
        assert scaled["client"]["size"][1] < large["rect"]["height"], scaled
        configure("--scale", "2")
        wait_for(lambda: client()["size"] == landscape["client"]["size"] and output()["scale"] == 2,
                 "restored output scale and keyboard reservation", session)

        # Space is the wide key in the bottom row of the overlay keyboard.
        keys = height - landscape["client"]["size"][1]
        assert 100 <= keys <= height // 2 + 12, ("five rows of keys under half of the turned output", keys)
        pointer.send(f"move {round(width * .47)} {round(height - keys / 10)} {width} {height}")
        pointer.send("press")
        pointer.send("release")
        wait_for(lambda: client()["text"] == "  this selection", "Space replaces the selected text", session)
        typed = capture("landscape-typed-with-osk", selection=False, require_caret=True)
        assert typed["client"]["selection"] == [], typed
        keyboard_or_logout(b"keyboard-toggle")
        wait_for(lambda: client()["size"][1] > landscape["client"]["size"][1], "resized after IME hide", session)
        # The headless seat can have no keyboard after the OSK disconnects. Check
        # the field and the stored GTK focus target here even without a painted caret.
        restored = capture("landscape-after-osk", selection=False)
        assert restored["client"]["text"] == "  this selection"
        assert restored["bottom_reserved_lp"] < typed["bottom_reserved_lp"]
        subprocess.run([control, "window", str(window["id"]), "fullscreen"], env=env, check=True, timeout=3)
        wait_for(lambda: not state()["windows"][0]["fullscreen"], "fullscreen exits to mobile maximization", session)
        maximized = capture("landscape-restored-maximized", selection=False, fullscreen=False)
        assert maximized["window"]["maximized"] and maximized["client"]["text"] == "  this selection"
        # A downward swipe over the external app's top edge raises the native panel.
        pointer.send(f"move {width//2} 4 {width} {height}")
        pointer.send("press")
        for y in (16, 36, 64, 96, 128):
            pointer.send(f"move {width//2} {y} {width} {height}")
        pointer.send("release")

        def panel_visible():
            path = result / "external-edge-panel.png"
            subprocess.run(["grim", path], env=env, check=True, timeout=3)
            text = subprocess.run(["tesseract", str(path), "stdout", "--psm", "11"],
                                  capture_output=True, text=True, timeout=5).stdout.lower()
            return "brightness" in text or "airplane" in text or "bluetooth" in text

        wait_for(panel_visible, "top edge raises Panel over external app", session)
        assert fixture.poll() is None
        keyboard_or_logout(b"logout")
        assert session.wait(timeout=12) == 0
        return {"portrait": before, "portrait_osk": portrait, "portrait_270_osk": reverse, "landscape_osk": landscape,
                "scaled_osk": scaled, "landscape_typed_osk": typed, "landscape_restored": restored,
                "restored_maximized": maximized, "keyboard_delivered": "Space", "external_edge_panel": True, "top_row_bubble_pixels": visible}


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--client":
        sys.exit(focused_client(Path(sys.argv[2])))
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--desktop-control", type=Path, required=True)
    parser.add_argument("--results", type=Path, required=True)
    args = parser.parse_args()
    args.results.mkdir(parents=True, exist_ok=True)
    evidence = exercise(args.stage.resolve(), args.desktop_control.resolve(), args.results.resolve())
    (args.results / "receipt.json").write_text(json.dumps(evidence, indent=2) + "\n")
    print("PASS caret visibility, fullscreen state, selection, input, rotation and scale")
