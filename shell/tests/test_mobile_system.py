#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise native mobile system information and a disposable login1 endpoint."""

import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import platform
import signal
import socket
import subprocess
import sys
import time

import gi

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for

gi.require_version("Atspi", "2.0")
from gi.repository import Atspi, Gio, GLib


BUS_NAME = "org.freedesktop.login1"
MANAGER = "/org/freedesktop/login1"
INSPECT = """
<node>
  <interface name="org.freedesktop.login1.Manager">
    <method name="CanReboot"><arg type="s" direction="out" /></method>
    <method name="CanPowerOff"><arg type="s" direction="out" /></method>
    <method name="CanSuspend"><arg type="s" direction="out" /></method>
    <method name="Reboot"><arg type="b" direction="in" /></method>
    <method name="PowerOff"><arg type="b" direction="in" /></method>
    <method name="Suspend"><arg type="b" direction="in" /></method>
    <method name="ListInhibitors"><arg type="a(ssssuu)" direction="out" /></method>
  </interface>
  <interface name="org.freedesktop.login1.Session">
    <property name="Active" type="b" access="read" />
    <property name="Remote" type="b" access="read" />
    <property name="Seat" type="(so)" access="read" />
  </interface>
</node>
"""


def mock_login1(work):
    # Deliberately register on the disposable session bus. The client also
    # sees that bus as its system bus only for this process and its descendants.
    bus = Gio.bus_get_sync(Gio.BusType.SESSION)
    interfaces = Gio.DBusNodeInfo.new_for_xml(INSPECT).interfaces

    def manager(_connection, _sender, _path, _interface, method, parameters, invocation):
        if method in {"CanReboot", "CanPowerOff", "CanSuspend"}:
            availability = "no" if method == "CanPowerOff" else "challenge"
            invocation.return_value(GLib.Variant("(s)", (availability,)))
        elif method == "ListInhibitors":
            owner = int((work / "idle.pid").read_text())
            inhibitor = ("sleep", "mobile test", "before-sleep fixture", "delay", os.getuid(), owner)
            invocation.return_value(GLib.Variant("(a(ssssuu))", ([inhibitor],)))
        else:
            with (work / "power-calls.jsonl").open("a") as calls:
                calls.write(json.dumps({"method": method, "parameters": parameters.unpack()}) + "\n")
            invocation.return_value(GLib.Variant("()", ()))

    def property_value(_connection, _sender, _path, _interface, name):
        return {
            "Active": GLib.Variant("b", True),
            "Remote": GLib.Variant("b", False),
            "Seat": GLib.Variant("(so)", ("seat0", MANAGER + "/seat/seat0")),
        }[name]

    bus.register_object(MANAGER, interfaces[0], manager, None, None)
    bus.register_object(MANAGER + "/session/auto", interfaces[1], None, property_value, None)
    bus.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
                  GLib.Variant("(su)", (BUS_NAME, 4)), GLib.VariantType.new("(u)"), Gio.DBusCallFlags.NONE, 2000)
    (work / "mock-login1.ready").touch()
    GLib.MainLoop().run()


def run_renderer(stage, work):
    assert os.environ.get("DBUS_SYSTEM_BUS_ADDRESS") == os.environ.get("DBUS_SESSION_BUS_ADDRESS")
    assert (work / "mock-login1.ready").exists()
    endpoint = work / "mobile-test.sock"
    lib = stage / "lib/mainline-shell"
    with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as control:
        control.bind(str(endpoint))
        control.listen()
        (work / "idle.pid").write_text(str(os.getpid()))
        env = dict(os.environ, MAINLINE_SHELL_MOBILE_CONTROL=str(endpoint), MAINLINE_SHELL_IDLE_PID=str(os.getpid()))
        renderer = subprocess.Popen([lib / "mainline-shell", "--wayland", "--shell",
                                     "--shell-helper", lib / "desktop.py"], env=env)
        (work / "renderer.pid").write_text(str(renderer.pid))
        try:
            return renderer.wait()
        finally:
            if renderer.poll() is None:
                renderer.terminate()
                renderer.wait(timeout=4)


def exercise(stage, result):
    work = Path(os.environ["XDG_RUNTIME_DIR"])
    lib = stage / "lib/mainline-shell"
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell/settings.json"
    settings.parent.mkdir(parents=True, mode=0o700)
    settings.write_text('{"language":0,"theme":"daylight","effects":2}\n')
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_SESSION_PROFILE="mobile",
               MAINLINE_SHELL_NESTED="0", MAINLINE_SHELL_MOBILE_SCALE="2", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=os.environ["DBUS_SESSION_BUS_ADDRESS"],
               PULSE_SERVER=f"unix:{work}/no-pulse")
    with ExitStack() as stack:
        mock = stack.enter_context(process([sys.executable, "-B", __file__, "--mock-login1", work], env,
                                           result / "login1.log"))
        wait_for((work / "mock-login1.ready").exists, "private login1", mock)
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test", "--", sys.executable,
                                              "-B", __file__, "--renderer", stage, work], env, result / "session.log"))
        display = wait_for(lambda: next((path for path in work.glob("wayland-*") if path.is_socket()), None),
                           "private mobile Wayland display", server)
        pid_file = work / "renderer.pid"
        pid = wait_for(lambda: int(pid_file.read_text()) if pid_file.exists() and pid_file.stat().st_size else None,
                       "mobile renderer", server)
        env["WAYLAND_DISPLAY"] = display.name
        Atspi.init()
        stack.callback(Atspi.exit)
        pointer = VirtualPointer(work, env)
        stack.callback(pointer.close)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=8)

        def output():
            return json.loads(run(lib / "mainline-desktop-control", "state"))["outputs"][0]

        def pose(rotation, expected, config=None):
            if config:
                run("wlr-randr", "--output", output()["name"], "--custom-mode", config, "--scale", "2")
            run(lib / "mainline-shell-output-modes", "--transform", output()["name"], rotation)
            wait_for(lambda: (output()["rect"]["width"], output()["rect"]["height"]) == expected,
                     f"viewport {expected}", server)

        def children(node):
            node.clear_cache()
            for i in range(node.get_child_count()):
                child = node.get_child_at_index(i)
                if child is not None:
                    yield child

        def page(frame):
            while GLib.MainContext.default().iteration(False):
                pass
            for app in children(Atspi.get_desktop(0)):
                if app.get_process_id() == pid:
                    return next((child for child in children(app) if child.get_name() == frame), None)
            return None

        def button(frame, name):
            try:
                group = page(frame)
                if group is None:
                    return None
                for item in children(group):
                    if item.get_name() != name:
                        continue
                    r = item.get_extents(Atspi.CoordType.WINDOW)
                    if r.width and r.height:
                        return r.x, r.y, r.width, r.height, item.get_state_set().contains(Atspi.StateType.SENSITIVE)
            except GLib.Error:
                return None

        def target(frame, name):
            try:
                return wait_for(lambda: button(frame, name), f"{name} in {frame}", server)
            except RuntimeError as error:
                capture("failed-" + name.replace(" ", "-"))
                active = [(branch.get_name(), [item.get_name() for item in children(branch)])
                          for app in children(Atspi.get_desktop(0)) if app.get_process_id() == pid
                          for branch in children(app)]
                raise RuntimeError(f"{error} ({active})") from error

        def click(frame, name, enabled=True):
            x, y, w, h, active = target(frame, name)
            assert active == enabled, (frame, name, active)
            move(x + w//2, y + h//2)
            time.sleep(.10)
            pointer.send("press")
            time.sleep(.04)
            pointer.send("release")
            time.sleep(.25)

        def move(x, y):
            model = output()["rect"]
            pointer.send(f"move {x} {y} {model['width']} {model['height']}")

        def capture(name):
            picture = result / (name + ".png")
            run("grim", picture)
            return picture

        def dimensions(frame, *controls):
            rects = {label: target(frame, label)[:4] for label in controls}
            assert all(w >= 48 and h >= 48 for _, _, w, h in rects.values()), rects
            return rects

        def facts(width, height):
            group = page("System information")
            if not group:
                return None
            text = group.get_description()
            return text if f"{width} × {height}" in text else None

        pose("90", (360, 640), "1280x720")
        # Home has no Settings key: Settings opens from its tile in Apps.
        wait_for(lambda: (entry := button("Home", "Apps")) and entry[3] >= 48, "portrait Home navigation", server)
        click("Home", "Apps")
        click("Applications", "Settings")
        target("Settings", "Connections")
        move(142, 480)
        pointer.send("scroll 15")
        time.sleep(.28)
        click("Settings", "System and session")
        click("System and session", "System information")
        text = wait_for(lambda: facts(360, 640), "system information on portrait surface", server)
        assert platform.release() in text and platform.machine() in text, text
        for label in ("Operating system", "Logical CPUs online", "Memory", "Available memory"):
            assert label in text, text
        portrait = dimensions("System information", "Back", "Refresh", "Storage")
        capture("system-portrait")
        pose("90", (320, 640), "1280x640")
        wait_for(lambda: facts(320, 640), "system information on compact phone", server)
        compact = dimensions("System information", "Back", "Refresh", "Storage")
        assert [r[3] for r in portrait.values()] == [r[3] for r in compact.values()]
        capture("system-compact")
        pose("90", (360, 640), "1280x720")
        wait_for(lambda: facts(360, 640), "restored 360 lp portrait", server)
        click("System information", "Refresh")
        wait_for(lambda: facts(360, 640), "refreshed portrait system facts", server)
        pose("0", (640, 360))
        landscape_text = wait_for(lambda: facts(640, 360), "system facts updated after rotation", server)
        landscape = dimensions("System information", "Back", "Refresh", "Storage")
        assert [r[3] for r in portrait.values()] == [r[3] for r in landscape.values()]
        capture("system-landscape")
        move(304, 156)
        pointer.send("scroll 15")
        time.sleep(.25)
        capture("system-landscape-scrolled")
        click("System information", "Storage")
        wait_for(lambda: page("Storage volumes"), "real storage view", server)
        capture("storage")
        os.kill(pid, signal.SIGUSR2)
        pose("90", (360, 640))
        wait_for(lambda: (entry := button("Home", "Apps")) and entry[3] >= 48, "restored portrait Home navigation", server)
        click("Home", "Apps")
        click("Applications", "Settings")
        target("Settings", "Connections")
        move(142, 480)
        pointer.send("scroll 15")
        time.sleep(.28)
        click("Settings", "System and session")
        click("System and session", "Power")
        power = dimensions("Power", "Lock session", "Suspend", "Log out", "Restart", "Power off")
        assert not button("Power", "Switch user"), "Switch offered without manager/seat capabilities"
        capture("power-portrait")
        requests = work / "power-calls.jsonl"
        click("Power", "Power off", enabled=False)
        assert page("Power") and not requests.exists(), "unavailable Power off changed state"
        click("Power", "Restart")
        confirmation = dimensions("Power action", "Cancel", "Restart")
        assert "Restart this computer?" in page("Power action").get_description()
        assert not button("Power action", "Power off") and not requests.exists()
        time.sleep(.28)
        capture("power-confirm-portrait")
        pose("0", (640, 360))
        wait_for(lambda: (entry := button("Power action", "Cancel")) and entry[3] == 48 and entry[0] > 100,
                 "landscape confirmation layout", server)
        wide_confirm = dimensions("Power action", "Cancel", "Restart")
        capture("power-confirm-landscape")
        click("Power action", "Cancel")
        target("Power", "Restart")
        assert not requests.exists(), "cancel sent a power request"
        click("Power", "Restart")
        click("Power action", "Restart")
        wait_for(requests.exists, "interactively authorized mock Reboot", server)
        calls = [json.loads(line) for line in requests.read_text().splitlines()]
        assert calls == [{"method": "Reboot", "parameters": [True]}], calls
        click("Power", "Log out")
        assert "Log out of this session?" in page("Power action").get_description()
        click("Power action", "Cancel")
        click("Power", "Suspend")
        def suspend_received():
            lines = requests.read_text().splitlines()
            return [json.loads(line) for line in lines] if len(lines) == 2 else None
        calls = wait_for(suspend_received, "interactively authorized mock Suspend", server)
        assert calls == [{"method": method, "parameters": [True]} for method in ("Reboot", "Suspend")], calls
        assert server.poll() is None
        (result / "receipt.json").write_text(json.dumps({
            "system_portrait": portrait, "system_compact": compact, "system_landscape": landscape, "facts_portrait": text,
            "facts_landscape": landscape_text, "power_menu": power, "confirm_portrait": confirmation,
            "confirm_landscape": wide_confirm, "login1_only": calls,
        }, indent=2, ensure_ascii=False) + "\n")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--mock-login1"]:
        mock_login1(Path(sys.argv[2]))
    elif sys.argv[1:2] == ["--renderer"]:
        sys.exit(run_renderer(Path(sys.argv[2]), Path(sys.argv[3])))
    else:
        start_private_test()
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("--stage", type=Path, required=True)
        parser.add_argument("--artifacts", type=Path, required=True)
        args = parser.parse_args()
        args.artifacts.mkdir(parents=True, exist_ok=True)
        exercise(args.stage.resolve(), args.artifacts.resolve())
        print("PASS native mobile System information and Power with private login1")
