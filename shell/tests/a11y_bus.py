#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Provide org.a11y.Bus on a disposable test session bus with a dbus-daemon a11y bus.

at-spi-bus-launcher picks dbus-broker-launch whenever its process belongs to a
systemd user unit. dbus-broker activates org.a11y.atspi.Registry only through
org.freedesktop.systemd1 on the session bus, which a private dbus-run-session
bus does not have, so the registry fails with "unit failed". The test result
would then depend on the caller's cgroup. This launcher always uses
dbus-daemon, which activates the registry directly, and serves the same
org.a11y.Bus and org.a11y.Status interfaces as the system launcher.
"""
import ctypes
import os
from pathlib import Path
import signal
import subprocess
import sys

from gi.repository import Gio, GLib
try:
    from gi.repository import GLibUnix
    add_signal = GLibUnix.signal_add
except ImportError:  # PyGObject before GLib 2.80 typelibs
    add_signal = GLib.unix_signal_add

CONFIGS = ("/etc/at-spi2/accessibility.conf", "/usr/share/defaults/at-spi2/accessibility.conf")
INTROSPECTION = """
<node>
  <interface name="org.a11y.Bus">
    <method name="GetAddress"><arg type="s" name="address" direction="out"/></method>
  </interface>
  <interface name="org.a11y.Status">
    <property name="IsEnabled" type="b" access="readwrite"/>
    <property name="ScreenReaderEnabled" type="b" access="readwrite"/>
  </interface>
</node>
"""


def start_daemon(runtime):
    config = next(path for path in CONFIGS if Path(path).is_file())
    socket_dir = runtime / "at-spi"
    socket_dir.mkdir(mode=0o700, exist_ok=True)
    libc = ctypes.CDLL(None, use_errno=True)

    def die_with_launcher():
        libc.prctl(1, signal.SIGTERM)  # PR_SET_PDEATHSIG

    daemon = subprocess.Popen(["dbus-daemon", f"--config-file={config}", "--nofork", "--print-address",
                               f"--address=unix:path={socket_dir / 'bus'}"],
                              stdout=subprocess.PIPE, text=True, preexec_fn=die_with_launcher)
    address = daemon.stdout.readline().strip()
    if not address:
        raise RuntimeError(f"accessibility dbus-daemon exited with {daemon.wait()}")
    return daemon, address


def main():
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    daemon, address = start_daemon(runtime)
    # Same defaults as the system launcher with the memory GSettings backend.
    state = {"IsEnabled": False, "ScreenReaderEnabled": False}
    loop = GLib.MainLoop()
    bus = Gio.bus_get_sync(Gio.BusType.SESSION)
    node = Gio.DBusNodeInfo.new_for_xml(INTROSPECTION)

    def call(connection, sender, path, interface, method, parameters, invocation):
        invocation.return_value(GLib.Variant("(s)", (address,)))

    def get_property(connection, sender, path, interface, name):
        return GLib.Variant("b", state[name])

    def set_property(connection, sender, path, interface, name, value):
        if state[name] != value.get_boolean():
            state[name] = value.get_boolean()
            connection.emit_signal(None, path, "org.freedesktop.DBus.Properties", "PropertiesChanged",
                                   GLib.Variant("(sa{sv}as)", (interface, {name: value}, [])))
        return True

    bus.register_object("/org/a11y/bus", node.interfaces[0], call, None, None)
    bus.register_object("/org/a11y/bus", node.interfaces[1], None, get_property, set_property)
    bus.connect("closed", lambda *_: loop.quit())
    add_signal(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
    add_signal(GLib.PRIORITY_DEFAULT, signal.SIGINT, loop.quit)
    Gio.bus_own_name_on_connection(bus, "org.a11y.Bus", Gio.BusNameOwnerFlags.DO_NOT_QUEUE,
                                   lambda *_: print(f"mainline private a11y bus: dbus-daemon {address}",
                                                    file=sys.stderr, flush=True),
                                   lambda *_: loop.quit())
    try:
        loop.run()
    finally:
        daemon.terminate()
        try:
            daemon.wait(timeout=3)
        except subprocess.TimeoutExpired:
            daemon.kill()
            daemon.wait()


if __name__ == "__main__":
    main()
