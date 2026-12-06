#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the mobile notification pages against the real private session daemon."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time
from PIL import Image

from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for

SERVICE = "org.freedesktop.Notifications"
OBJECT = "/org/freedesktop/Notifications"


def run(stage, result, fractional_detail=False):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, Gio, GLib

    with tempfile.TemporaryDirectory(prefix="ml-notices.") as directory, ExitStack() as stack:
        work = Path(directory)
        env = os.environ.copy()
        for name in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK", "AT_SPI_BUS_ADDRESS",
                     "DBUS_SESSION_BUS_ADDRESS", "NO_AT_BRIDGE", "PIPEWIRE_REMOTE", "PIPEWIRE_RUNTIME_DIR", "PULSE_SERVER"):
            env.pop(name, None)
        for name in ("HOME", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"):
            path = work / ("run" if name == "XDG_RUNTIME_DIR" else name.lower())
            path.mkdir(mode=0o700)
            env[name] = str(path)
        lib = stage / "lib/mainline-shell"
        env.update(MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_MOBILE_SCALE="2",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={work}/absent-system", LC_ALL="C.UTF-8", LANG="C.UTF-8",
                   GIO_USE_VFS="local", MAINLINE_TRACE_INPUT="1")
        if fractional_detail:
            env.update(MAINLINE_SHELL_PROFILE="1", MAINLINE_SHELL_GPU="0")
        config = Path(env["XDG_CONFIG_HOME"]) / "mainline-shell"
        config.mkdir(mode=0o700)
        (config / "settings.json").write_text('{"language":0,"theme":"daylight","effects":2}')
        session = stack.enter_context(process([stage / "bin/mainline-shell-mobile", "--headless-test"],
                                              env, result / "session.log"))
        runtime = Path(env["XDG_RUNTIME_DIR"])
        display = wait_for(lambda: next((path for path in runtime.glob("ml-mobile.*/wayland-*")
                                         if path.is_socket()), None), "private Wayland", session)
        env.update(XDG_RUNTIME_DIR=str(display.parent), WAYLAND_DISPLAY=display.name)
        pid_file = display.parent / "mainline-shell/shell.pid"
        renderer = wait_for(lambda: int(pid_file.read_text()) if pid_file.exists() else None,
                            "mobile renderer", session)
        renderer_env = dict(item.split(b"=", 1) for item in Path(f"/proc/{renderer}/environ").read_bytes().split(b"\0")
                            if b"=" in item)
        address = os.fsdecode(renderer_env[b"DBUS_SESSION_BUS_ADDRESS"])
        endpoint = os.fsdecode(renderer_env[b"MAINLINE_SHELL_NOTIFICATIONS_SOCKET"])
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = address
        os.environ.pop("AT_SPI_BUS_ADDRESS", None)
        Atspi.init()
        bus = Gio.DBusConnection.new_for_address_sync(address,
                  Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION, None, None)
        received, closed = [], []
        for name, sink in (("ActionInvoked", received), ("NotificationClosed", closed)):
            bus.signal_subscribe(None, SERVICE, name, OBJECT, None, Gio.DBusSignalFlags.NONE,
                                 lambda *_args, sink=sink: sink.append(_args[-1].unpack()))
        wait_for(lambda: Path(endpoint).is_socket(), "native notification service", session)

        def state():
            with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as peer:
                peer.settimeout(4)
                peer.connect(endpoint)
                return json.loads(peer.recv(65536))

        def notify(summary, actions=(), body="An actual notification delivered over this session bus."):
            payload = GLib.Variant("(susssasa{sv}i)", ("Private mobile fixture", 0, "", summary,
                                      body, list(actions), {"resident": GLib.Variant("b", True)}, 0))
            return bus.call_sync(SERVICE, OBJECT, SERVICE, "Notify", payload, None,
                                 Gio.DBusCallFlags.NO_AUTO_START, 4000, None).unpack()[0]

        def receipt_signal(sink, expected):
            while GLib.MainContext.default().iteration(False):
                pass
            return expected in sink

        def named(parent, name, role=None):
            try:
                parent.clear_cache()
                return next((child for index in range(parent.get_child_count())
                             if (child := parent.get_child_at_index(index)) and child.get_name() == name
                             and (role is None or child.get_role() == role)), None)
            except GLib.Error:
                return None

        app = wait_for(lambda: named(Atspi.get_desktop(0), "Mainline Shell", Atspi.Role.APPLICATION),
                       "Mobile accessibility tree", session)

        def page(name):
            return wait_for(lambda: named(app, name, Atspi.Role.FRAME), f"visible {name}", session)

        def item(frame, name):
            return wait_for(lambda: named(frame, name), f"visible {name}", session)

        def area(frame, name, height=None):
            def measured():
                node = named(frame, name)
                if node is None:
                    return None
                rect = node.get_extents(Atspi.CoordType.WINDOW)
                if rect.width <= 0 or rect.height <= 0 or (height is not None and rect.height != height):
                    return None
                return [rect.x, rect.y, rect.width, rect.height]
            return wait_for(measured, f"visible bounds for {name}", session)

        def snap(name, text=None):
            path = result / (name + ".png")
            subprocess.run(["grim", path], env=env, check=True, timeout=4)
            return text is None or text in subprocess.check_output(
                ["tesseract", path, "stdout", "--psm", "11"],
                env=dict(env, OMP_THREAD_LIMIT="1"), stderr=subprocess.DEVNULL, text=True, timeout=8)

        control = lib / "mainline-desktop-control"
        modes = lib / "mainline-shell-output-modes"

        def output():
            return json.loads(subprocess.check_output([control, "state"], env=env, timeout=3))["outputs"][0]

        head = output()
        assert head["scale"] == 2, head
        pointer = VirtualPointer(work, env)
        stack.callback(pointer.close)

        def transform(value):
            degrees = "0" if value == "normal" else value
            subprocess.run([modes, "--transform", head["name"], degrees], env=env, check=True, timeout=4)
            wait_for(lambda: output()["transform"] == value, "touch output transform", session)
            time.sleep(.28)

        def resize(width, height):
            subprocess.run(["wlr-randr", "--output", head["name"], "--custom-mode",
                            f"{width * 2}x{height * 2}@60Hz", "--transform", "normal", "--scale", "2"],
                           env=env, check=True, timeout=4)
            wait_for(lambda: (output()["rect"]["width"], output()["rect"]["height"]) == (width, height),
                     f"notification viewport {width}x{height}", session)
            time.sleep(.28)

        def move(x, y):
            head = output()
            width, height = (head["rect"][key] for key in ("width", "height"))
            pointer.send(f"move {x} {y} {width} {height}")

        def tap(frame, name):
            x, y, width, height = area(frame, name)
            assert width > 0 and height > 0, (name, x, y, width, height)
            move(x + width // 2, y + height // 2)
            pointer.send("press")
            pointer.send("release")
            return [x, y, width, height]

        transform("90")
        if fractional_detail:
            body = "Remember to open the report tomorrow."
            title = "Private action message"
            tap(page("Home"), "Panel")
            panel = page("Panel")
            tap(panel, "Notifications")
            tap(panel, "Do not disturb: off")
            wait_for(lambda: state()["dnd"], "DND before posting the test notification", session)
            live = notify(title, ("open", "Open fixture"), body)
            tap(panel, "History")
            tap(page("Notifications"), title)
            detail = page("Notification")
            assert body in detail.get_description()
            move(4, 4)

            def measure(scale):
                mode = (round(640 * scale), round(360 * scale))
                subprocess.run(["wlr-randr", "--output", head["name"], "--custom-mode",
                                f"{mode[0]}x{mode[1]}@60Hz", "--transform", "90", "--scale", str(scale)],
                               env=env, check=True, timeout=5)
                state = output()
                assert state["scale"] == scale and state["transform"] == "90", state
                assert (state["rect"]["width"], state["rect"]["height"]) == (360, 640), state
                tag = f"detail-{round(scale * 100)}"
                frame_path = result / f"{tag}.png"

                def painted():
                    # The body begins below the app and title; isolate it from action labels.
                    action = area(detail, "Open fixture", 48)
                    subprocess.run(["grim", "-o", head["name"], frame_path], env=env, check=True, timeout=4)
                    with Image.open(frame_path) as frame:
                        if frame.size != mode[::-1]:
                            return None
                        box = tuple(round(extent * scale) for extent in (14, 178, 312, action[1] - 3))
                        crop = frame.crop(box).convert("L")
                    crop = crop.resize((crop.width * 2, crop.height * 2), Image.Resampling.LANCZOS)
                    body_path = result / f"{tag}-body.png"
                    crop.save(body_path)
                    text = subprocess.check_output(
                        ["tesseract", body_path, "stdout", "--psm", "6"], stderr=subprocess.DEVNULL,
                        env=dict(env, OMP_THREAD_LIMIT="1"), text=True, timeout=5).strip()
                    if not " ".join(text.split()).startswith("Remember to open the report"):
                        return None
                    return {"body_lines": text.splitlines(), "action_lp": action, "png_size": mode[::-1]}

                return wait_for(painted, f"painted notification at {scale}×", session)

            phases = {str(scale): measure(scale) for scale in (2, 1, 1.25, 1.5)}
            (result / "fractional-detail.json").write_text(json.dumps(phases, indent=2) + "\n")
            assert all(phase["action_lp"] == phases["2"]["action_lp"] for phase in phases.values()), phases
            assert all(phase["body_lines"] == phases["2"]["body_lines"] for phase in phases.values()), phases
            assert " ".join(phases["2"]["body_lines"]) == body, phases
            tap(detail, "Open fixture")
            wait_for(lambda: receipt_signal(received, (live, "open")), "action after live scale changes", session)
            return {"phases": phases, "invoked": received}

        banner = notify("Private live banner")
        wait_for(lambda: state()["banner"] == banner, "real overlay banner", session)
        wait_for(lambda: snap("portrait-banner", "Private live banner"), "visible text in live banner", session)
        bus.call_sync(SERVICE, OBJECT, SERVICE, "CloseNotification", GLib.Variant("(u)", (banner,)),
                      None, Gio.DBusCallFlags.NO_AUTO_START, 4000, None)
        wait_for(lambda: not state()["banner"] and not state()["total"], "application closes banner", session)
        tap(page("Home"), "Panel")
        panel = page("Panel")
        time.sleep(.4)
        tap(panel, "Notifications")
        time.sleep(.4)
        portrait = {name: area(panel, name) for name in ("Controls", "Notifications", "History", "Clear history")}
        assert all(w >= 48 and h == 48 for _, _, w, h in portrait.values()), portrait
        tap(panel, "Do not disturb: off")
        wait_for(lambda: state()["dnd"], "DND control changes the daemon", session)
        item(panel, "Do not disturb: on")
        live = notify("Private action message", ("open", "Open fixture"))
        wait_for(lambda: state()["total"] == 1 and not state()["banner"], "DND suppresses subsequent banners", session)
        item(panel, "Private action message")
        snap("portrait-notices")
        tap(panel, "Private action message")
        _, _, w, h = area(panel, "Open fixture")
        assert w >= 48 and h == 48, (w, h)
        snap("portrait-notice-expanded")
        tap(panel, "Open fixture")
        wait_for(lambda: receipt_signal(received, (live, "open")), "notification action D-Bus signal", session)
        tap(panel, "History")
        history = page("Notifications")
        snap("portrait-history")
        tap(history, "Private action message")
        detail = page("Notification")
        assert "An actual notification" in detail.get_description()
        assert area(detail, "History")[2:] == [48, 48]
        snap("portrait-detail")
        transform("270")
        detail = page("Notification")
        assert "Private action message" in detail.get_description()
        assert area(detail, "History")[2:] == [48, 48]
        snap("portrait-detail-inverted")
        transform("normal")
        detail = page("Notification")
        assert area(detail, "History")[2:] == [48, 48]
        snap("landscape-detail")
        tap(detail, "Remove")
        wait_for(lambda: state()["total"] == 0, "remove selected item", session)
        wait_for(lambda: receipt_signal(closed, (live, 2)), "notification dismiss D-Bus signal", session)
        history = page("Notifications")
        assert history.get_description() == "No notifications"
        snap("landscape-empty")
        for number in range(6):
            notify(f"History item {number}")
        wait_for(lambda: state()["total"] == 6 and not state()["banner"], "DND persisted with six items", session)
        item(history, "History item 5")
        move(600, 211)
        pointer.send("scroll 60")
        x, y, w, h = area(history, "Next", 48)
        assert w >= 48 and h == 48, (x, y, w, h)
        snap("landscape-history-scrolled")
        tap(history, "Next")
        item(history, "History item 1")
        move(600, 162)
        pointer.send("scroll -60")
        area(history, "Clear history", 48)
        tap(history, "Clear history")
        wait_for(lambda: state()["total"] == 0, "clear all history", session)
        resize(320, 520)
        area(history, "Clear history", 48)
        snap("compact-history")
        tap(history, "Panel")
        panel = page("Panel")
        time.sleep(.4)
        compact = {name: area(panel, name) for name in ("Controls", "Notifications", "History", "Clear history")}
        assert all(w >= 48 and h == 48 for _, _, w, h in compact.values()), compact
        snap("compact-notices")
        resize(640, 360)
        landscape = {name: area(panel, name) for name in ("Controls", "Notifications", "History", "Clear history")}
        assert all(w >= 48 and h == 48 for _, _, w, h in landscape.values()), landscape
        assert landscape["Notifications"][0] > 420, landscape
        snap("landscape-notices")
        tap(panel, "Controls")
        item(panel, "Brightness")
        return {"portrait_lp": portrait, "landscape_lp": landscape, "compact_lp": compact, "scale": head["scale"],
                "live_banner": banner, "dnd": True, "invoked": received, "dismissed": [live, 2],
                "history_scroll_and_pagination": True, "clear": True, "controls_returned": True}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--results", type=Path, required=True)
    parser.add_argument("--fractional-detail", action="store_true", help="Keep a notice open across live output scales")
    args = parser.parse_args()
    result = args.results.resolve()
    result.mkdir(parents=True, exist_ok=True)
    report = run(args.stage.resolve(), result, args.fractional_detail)
    (result / "receipt.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report))


if __name__ == "__main__":
    main()
