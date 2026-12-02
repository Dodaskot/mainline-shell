#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check Wayland portal routing when Sway and Mainline share a login UID."""

import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import time

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import wait_for


DESKTOP = "org.freedesktop.portal.Desktop"
DESKTOP_PATH = "/org/freedesktop/portal/desktop"
GTK = "org.freedesktop.impl.portal.desktop.gtk"
STORE = "org.freedesktop.impl.portal.PermissionStore"
STORE_PATH = "/org/freedesktop/impl/portal/PermissionStore"
TABLE = "mainline-isolation-fixture"


def dbus(env, *args):
    return subprocess.check_output(["gdbus", "call", "--session", *args], env=env, text=True, timeout=12)


def owner(env, name):
    return dbus(env, "--dest", "org.freedesktop.DBus", "--object-path", "/org/freedesktop/DBus",
                "--method", "org.freedesktop.DBus.GetConnectionUnixProcessID", name)


def store(env, value=None):
    args = ("SetValue", TABLE, "true", "session", f"<'{value}'>") if value else ("Lookup", TABLE, "session")
    method, *params = args
    return dbus(env, "--dest", STORE, "--object-path", STORE_PATH, "--method", f"{STORE}.{method}", *params)


def choose(document, image):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, Gio, GLib

    bus = Gio.bus_get_sync(Gio.BusType.SESSION)
    flags = Gio.DBusCallFlags.NONE

    def call(interface, method, params=None):
        return bus.call_sync(DESKTOP, DESKTOP_PATH, interface, method, params, None, flags, 15000, None).unpack()

    xml, = call("org.freedesktop.DBus.Introspectable", "Introspect")
    assert "org.freedesktop.portal.FileChooser" in xml
    if os.environ["XDG_CURRENT_DESKTOP"] == "Mainline":
        assert "org.freedesktop.portal.ScreenCast" not in xml
    results = []
    subscription = bus.signal_subscribe(DESKTOP, "org.freedesktop.portal.Request", "Response", None, None,
                                        Gio.DBusSignalFlags.NONE,
                                        lambda *args: results.append(args[-1].unpack()))
    request, = call("org.freedesktop.portal.FileChooser", "OpenFile", GLib.Variant("(ssa{sv})", (
        "", "Open the session fixture", {
            "handle_token": GLib.Variant("s", "mainline_session_fixture"),
            "current_folder": GLib.Variant("ay", os.fsencode(document.parent) + b"\0"),
        },
    )))
    assert request.startswith(f"{DESKTOP_PATH}/request/")
    Atspi.init()

    def visit(node, test):
        if node is None:
            return None
        node.clear_cache()
        if test(node):
            return node
        for index in range(node.get_child_count()):
            match = visit(node.get_child_at_index(index), test)
            if match:
                return match
        return None

    def poll(predicate):
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                found = predicate()
                if found:
                    return found
            except GLib.Error:
                pass
            time.sleep(.05)
        raise AssertionError("GTK portal chooser did not reach its expected state")

    desktop = Atspi.get_desktop(0)
    chooser = poll(lambda: visit(desktop, lambda item: item.get_role() == Atspi.Role.FILE_CHOOSER))
    poll(lambda: visit(chooser, lambda item: item.get_name() == document.name and
                       item.get_state_set().contains(Atspi.StateType.SELECTED)))
    accept = poll(lambda: visit(chooser, lambda item: item.get_role() == Atspi.Role.PUSH_BUTTON and
                                item.get_name() in ("Open", "Select")))
    subprocess.run(["grim", image], check=True, timeout=6)
    assert accept.do_action(0)
    status, response = poll(lambda: results)[0]
    assert status == 0 and response["uris"] == [document.as_uri()], results
    bus.signal_unsubscribe(subscription)


def exercise(stage, out):
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    lib = stage / "lib/mainline-shell"
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "xdg-desktop-portal"
    config.mkdir(parents=True)
    shutil.copyfile(stage / "share/xdg-desktop-portal/mainline-portals.conf", config / "mainline-portals.conf")
    (config / "sway-portals.conf").write_text("[preferred]\ndefault=gtk\n")
    document = Path(os.environ["HOME"]) / "portal-document/тест файла.txt"
    document.parent.mkdir()
    document.write_text("The same file is available in both desktop sessions\n", encoding="utf-8")
    initial = dict(os.environ, GDK_BACKEND="wayland", LC_ALL="C.UTF-8", GTK_USE_PORTAL="0",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", WLR_RENDERER="pixman",
                   WLR_HEADLESS_OUTPUTS="1")
    for key in ("PIPEWIRE_RUNTIME_DIR", "PIPEWIRE_REMOTE", "PIPEWIRE_CONFIG_DIR", "PIPEWIRE_CONFIG_NAME",
                "PULSE_RUNTIME_PATH", "PULSE_SERVER"):
        initial.pop(key, None)
    def verify_chooser(env, name):
        subprocess.run([sys.executable, "-B", __file__, "--choose", document, out / f"{name}.png"],
                       env=env, check=True, timeout=35)
        return owner(env, GTK)

    with ExitStack() as stack:
        pipe = stack.enter_context(process(["pipewire"], initial, out / "pipewire.log"))
        wait_for((runtime / "pipewire-0").is_socket, "shared user audio socket", pipe)
        sway_cfg = runtime / "sway.conf"
        sway_cfg.write_text("xwayland disable\noutput * background #25304a solid_color\n")
        sway = stack.enter_context(process(["sway", "--config", sway_cfg],
                                            dict(initial, WLR_BACKENDS="headless"), out / "sway.log"))
        display = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                           "outer Sway", sway)
        outer = dict(initial, WAYLAND_DISPLAY=display, XDG_CURRENT_DESKTOP="Sway", XDG_SESSION_TYPE="wayland")
        subprocess.run(["dbus-update-activation-environment", "WAYLAND_DISPLAY", "XDG_CURRENT_DESKTOP",
                        "XDG_SESSION_TYPE"], env=outer, check=True)
        old_gtk = verify_chooser(outer, "sway-before")
        store(outer, "sway")

        # Exercise the native entry point without opening DRM on the host. A test
        # shim only adds the headless backend after the launcher picks its runtime.
        shim = runtime / "test-lib"
        shim.mkdir()
        for name in lib.iterdir():
            if name.name != "mainline-compositor":
                (shim / name.name).symlink_to(name)
        target = shim / "mainline-compositor"
        target.write_text(f"#!/bin/sh\nset -eu\nprintf '%s\\n' \"${{PIPEWIRE_RUNTIME_DIR-}}\" > \"$XDG_RUNTIME_DIR/test-audio\"\n"
                          f"printf '%s\\n' \"$DBUS_SESSION_BUS_ADDRESS\" > \"$XDG_RUNTIME_DIR/test-bus\"\n"
                          f"exec {shlex.quote(str(lib / 'mainline-compositor'))} --headless-test \"$@\"\n")
        target.chmod(0o700)
        desktop = stack.enter_context(process([stage / "bin/mainline-shell-session", "--direct"],
                                               dict(initial, MAINLINE_SHELL_LIBDIR=str(shim)), out / "mainline.log"))
        local = wait_for(lambda: next((item.parent for item in runtime.glob("ml-desktop.*/test-bus") if item.stat().st_size), None),
                         "private native runtime", desktop)
        mainline = dict(initial, XDG_RUNTIME_DIR=str(local), WAYLAND_DISPLAY="wayland-0", XDG_CURRENT_DESKTOP="Mainline",
                        DBUS_SESSION_BUS_ADDRESS=(local / "test-bus").read_text().strip(),
                        PIPEWIRE_RUNTIME_DIR=(local / "test-audio").read_text().strip())
        assert mainline["DBUS_SESSION_BUS_ADDRESS"] != outer["DBUS_SESSION_BUS_ADDRESS"]
        assert mainline["PIPEWIRE_RUNTIME_DIR"] == str(runtime)
        core = subprocess.check_output(["pw-cli", "info", "0"], env=mainline, text=True, timeout=6)
        assert "PipeWire:Interface:Core" in core
        wait_for((local / mainline["WAYLAND_DISPLAY"]).is_socket, "Mainline display", desktop)
        new_gtk = verify_chooser(mainline, "mainline")
        assert old_gtk != new_gtk
        store(mainline, "mainline")
        assert "'sway'" in store(outer) and "'mainline'" in store(mainline)
        outer_data = Path(initial["XDG_DATA_HOME"]) / "flatpak/db" / TABLE
        inner_data = local / "portal-data/flatpak/db" / TABLE
        wait_for(inner_data.is_file, "Mainline portal state isolated from Sway", desktop)
        assert outer_data.is_file() and outer_data.read_bytes() != inner_data.read_bytes()
        assert verify_chooser(outer, "sway-after") == old_gtk
        desktop.terminate()
        desktop.wait(timeout=10)
        wait_for(lambda: not local.exists(), "private runtime removed after logout", sway)
        assert "'sway'" in store(outer)

    (out / "receipt.json").write_text(json.dumps({
        "scope": "two simultaneous Wayland sessions with virtual outputs, same test user",
        "tested": ["native launcher gets its own runtime and D-Bus", "GTK FileChooser chooses the same UTF-8 path",
                   "Mainline FileChooser on Mainline and Sway FileChooser stays on Sway", "permission databases isolated",
                   "host audio socket still usable", "ScreenCast disabled on Mainline", "private runtime cleaned after logout"],
    }, indent=2) + "\n")
    print("PASS separate Mainline and Sway activation, FileChooser, portal state and logout", flush=True)


if __name__ == "__main__":
    if sys.argv[1:2] == ["--choose"]:
        choose(*(Path(item) for item in sys.argv[2:]))
    else:
        start_private_test()
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("--stage", type=Path, required=True)
        parser.add_argument("--artifacts", type=Path, required=True)
        args = parser.parse_args()
        args.artifacts.mkdir(parents=True, exist_ok=True)
        exercise(args.stage.resolve(), args.artifacts.resolve())
