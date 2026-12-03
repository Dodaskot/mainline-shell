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

from PIL import Image

from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


def focused_client(state_file):
    import gi
    gi.require_version("Gtk", "3.0")
    gi.require_version("Gdk", "3.0")
    from gi.repository import Gdk, GLib, Gtk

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

        css = Gtk.CssProvider()
        css.load_from_data(b"#fixture { background: #102437; } #fixture label { color:#d5e0ef; } "
                           b"#fixture-bottom-entry { background:#ff5944; color:#102437; min-height:36px; }")
        Gtk.StyleContext.add_provider_for_screen(Gdk.Screen.get_default(), css,
                                                 Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)

        def publish():
            position = entry.translate_coordinates(window, 0, 0)
            if position is None:
                return False
            payload = {"size": list(window.get_size()), "entry": [*position, entry.get_allocated_width(),
                       entry.get_allocated_height()], "focused": entry.is_focus(),
                       "selection": list(entry.get_selection_bounds()), "text": entry.get_text()}
            temporary = state_file.with_suffix(".tmp")
            temporary.write_text(json.dumps(payload))
            temporary.replace(state_file)
            return False

        window.connect("size-allocate", lambda *_: GLib.idle_add(publish))
        entry.connect("changed", lambda *_: GLib.idle_add(publish))
        window.show_all()
        entry.grab_focus()
        entry.select_region(0, 6)
        GLib.idle_add(publish)

    app.connect("activate", activate)
    return app.run([sys.argv[0]])


def exercise(stage, control, result):
    with tempfile.TemporaryDirectory(prefix="ml-ime.", dir="/tmp") as directory, ExitStack() as stack:
        work = Path(directory)
        env = os.environ.copy()
        for name in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK", "DBUS_SESSION_BUS_ADDRESS"):
            env.pop(name, None)
        for name in ("HOME", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"):
            location = work / name.lower()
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
        subprocess.run([control, "window", str(window["id"]), "fullscreen"], env=env, check=True, timeout=3)
        wait_for(lambda: state()["windows"][0]["fullscreen"], "fullscreen state", session)

        def capture(name, *, selection=True):
            path = result / (name + ".png")
            subprocess.run(["grim", path], env=env, check=True, timeout=3)
            current = state()["windows"][0]
            current_client = client()
            scale = output()["scale"]
            with Image.open(path) as frame:
                pixels = sum(red > 220 and green < 120 and blue < 115
                             for red, green, blue in frame.convert("RGB").get_flattened_data())
                assert pixels > frame.width * current_client["entry"][3] * scale * .60, (name, pixels)
            assert current["fullscreen"] and current["id"] == window["id"], (name, current)
            assert current_client["focused"], (name, current_client)
            if selection:
                assert current_client["text"] == "Retain this selection", current_client
                assert current_client["selection"] == [0, 6], current_client
            return {"output": output(), "window": current, "client": current_client, "field_pixels": pixels}

        before = capture("portrait-before-osk")
        keyboard_or_logout(b"keyboard-toggle")
        wait_for(lambda: client()["size"][1] < before["client"]["size"][1],
                 "fullscreen reserves keyboard", session)
        portrait = capture("portrait-with-osk")
        configure("--transform", head["name"], "0")
        head = wait_for(lambda: output() if output()["transform"] == "normal" else None,
                        "landscape with visible keyboard", session)
        width, height = head["rect"]["width"], head["rect"]["height"]
        wait_for(lambda: client()["size"][0] == width, "rotated client allocation", session)
        landscape = capture("landscape-with-osk")
        assert landscape["client"]["size"][1] < height, landscape

        configure("--scale", "1")
        large = wait_for(lambda: output() if output()["scale"] == 1 else None, "larger logical output", session)
        wait_for(lambda: client()["size"][0] == large["rect"]["width"], "scaled client allocation", session)
        scaled = capture("landscape-scale1-with-osk")
        assert scaled["client"]["size"][1] < large["rect"]["height"], scaled
        configure("--scale", "2")
        wait_for(lambda: client()["size"][0] == width and output()["scale"] == 2, "restored output scale", session)

        pointer = VirtualPointer(work, env)
        stack.callback(pointer.close)
        pointer.send(f"move {round(width * 3.5 / 6)} {height - 23} {width} {height}")
        pointer.send("press")
        pointer.send("release")
        wait_for(lambda: client()["text"] == "  this selection", "Space replaces the selected text", session)
        keyboard_or_logout(b"keyboard-toggle")
        wait_for(lambda: client()["size"][1] > landscape["client"]["size"][1], "resized after IME hide", session)
        restored = capture("landscape-after-osk", selection=False)
        assert restored["client"]["text"] == "  this selection"
        assert fixture.poll() is None
        keyboard_or_logout(b"logout")
        assert session.wait(timeout=12) == 0
        return {"portrait": before, "portrait_osk": portrait, "landscape_osk": landscape,
                "scaled_osk": scaled, "landscape_restored": restored, "keyboard_delivered": "Space"}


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
