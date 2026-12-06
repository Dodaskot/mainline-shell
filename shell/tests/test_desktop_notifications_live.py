#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise live desktop notification history on the real session bus and layer shell."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import select
import socket
import subprocess
import sys
import time

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import wait_for


SERVICE = "org.freedesktop.Notifications"
PATH = "/org/freedesktop/Notifications"


def exercise(artifacts, stage):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, Gio, GLib

    artifacts.mkdir(parents=True, exist_ok=True)
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    endpoint = runtime / "mainline-shell/notices.sock"
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    (config / "settings.json").write_text('{"language":0,"theme":"daylight","animation":"off"}')
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
               MAINLINE_SHELL_SESSION="1", MAINLINE_SHELL_NOTIFICATIONS_SOCKET=str(endpoint),
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", WLR_HEADLESS_OUTPUTS="1",
               GDK_BACKEND="wayland", GTK_USE_PORTAL="0")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    bus = Gio.bus_get_sync(Gio.BusType.SESSION)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   check=True, stdout=subprocess.DEVNULL, timeout=4)
    Atspi.init()
    root = Atspi.get_desktop(0)

    def item(name, focused=False):
        while GLib.MainContext.default().iteration(False):
            pass

        def find(node):
            try:
                node.clear_cache()
                states = node.get_state_set()
                if (node.get_name() == name and states.contains(Atspi.StateType.SHOWING) and
                        (not focused or states.contains(Atspi.StateType.FOCUSED))):
                    return node
                for index in range(node.get_child_count()):
                    if (child := node.get_child_at_index(index)) and (found := find(child)):
                        return found
            except GLib.Error:
                return None

        return find(root)

    def notify(summary, replace=0, actions=()):
        args = GLib.Variant("(susssasa{sv}i)", ("Live notification fixture", replace, "", summary,
                                               "A real message", list(actions), {}, 0))
        return bus.call_sync(SERVICE, PATH, SERVICE, "Notify", args, None,
                             Gio.DBusCallFlags.NO_AUTO_START, 3000, None).unpack()[0]

    received = []
    bus.signal_subscribe(None, SERVICE, "ActionInvoked", PATH, None, Gio.DBusSignalFlags.NONE,
                         lambda _bus, _sender, _path, _iface, _signal, payload: received.append(payload.unpack()))
    with ExitStack() as stack:
        wm = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                         env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()),
                                                       None), "private Wayland", wm)
        daemon = stack.enter_context(process([sys.executable, "-B", lib / "notifications.py"],
                                             env, artifacts / "daemon.log"))
        wait_for(endpoint.is_socket, "notification service", daemon)
        # Suppress banners so focus belongs to the history panel throughout.
        with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as peer:
            peer.settimeout(4)
            peer.connect(str(endpoint))
            peer.recv(65536)
            peer.sendall(b"dnd 1")
            assert json.loads(peer.recv(65536))["dnd"]
        desktop = stack.enter_context(process([sys.executable, "-B", lib / "desktop_chrome.py"],
                                               env, artifacts / "desktop.log"))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"

        def wait(name, focused=False):
            return wait_for(lambda: item(name, focused), name, desktop)

        def activate(name):
            actions = wait(name).get_action_iface()
            assert actions and actions.get_n_actions() and actions.do_action(0), name

        def key(code):
            for value in (1, 0):
                keyboard.stdin.write(f"k {code} {value}\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"

        def capture(name):
            subprocess.run(["grim", artifacts / f"{name}.png"], env=env, check=True, timeout=4)

        notify("Original notification")
        activate("Notifications")
        wait("Original notification")
        capture("01-open")

        identifier = notify("Arrived with panel open", actions=("open", "Open source"))
        try:
            wait("Arrived with panel open")
        finally:
            capture("02-after-delivery")
        for _ in range(12):
            if item("Open source", focused=True):
                break
            key(15)  # Tab through the real keyboard focus chain.
            time.sleep(.035)
        wait("Open source", focused=True)
        notify("Arrived while action focused")
        wait("Arrived while action focused")
        wait("Open source", focused=True)
        key(28)  # Enter on the preserved action button.
        wait_for(lambda: not item("Open source") and (identifier, "open") in received,
                 "action reaches the original sender and disappears", desktop)
        capture("03-after-action")

        for index in range(1, 6):
            notify(f"History fixture {index}")
        wait("History fixture 5")
        activate("Older")
        wait("History fixture 1")
        assert not item("History fixture 5")
        notify("Newest on another page")
        wait("History fixture 2")
        assert not item("Newest on another page")
        capture("04-older-page")
        activate("Newer")
        wait("Newest on another page")
        capture("05-newest-page")

        assert wait("Live notification fixture")
        activate("Dismiss notification")
        wait_for(lambda: not item("Newest on another page"), "dismiss removes the displayed notification", desktop)
        activate("Clear history")
        wait("No notifications")
        capture("06-cleared")
        notify("After clearing history")
        wait("After clearing history")

        key(1)  # Escape dismisses the transient Notifications sheet.
        wait_for(lambda: not item("After clearing history"), "notification popup closed", desktop)
        with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as peer:
            peer.settimeout(4)
            peer.connect(str(endpoint))
            peer.recv(65536)
            peer.sendall(b"dnd 0")
            assert not json.loads(peer.recv(65536))["dnd"]
        banner = notify("Notification banner", actions=("banner", "Open banner source"))
        wait("Notification banner")
        capture("07-banner")
        activate("Open banner source")
        wait_for(lambda: not item("Open banner source") and (banner, "banner") in received,
                 "banner action reaches its sender and closes the banner", daemon)
        activate("Notifications")
        wait("After clearing history")
        daemon.terminate()
        daemon.wait(timeout=4)
        wait("Notifications are unavailable")
        capture("08-service-stopped")
        key(1)  # Escape dismisses the transient Notifications sheet.
    print("PASS live delivery, action identity and focus, paging, dismiss, clear, reopen, and service disconnect")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    exercise(args.artifacts.resolve(), args.stage.resolve())
