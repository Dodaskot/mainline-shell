#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the native sleep guard against a disposable logind on a private bus."""
import os
from pathlib import Path
import select
import subprocess
import sys
import time
from unittest.mock import patch

from gi.repository import Gio, GLib
from private_bus import start_private_test

sys.path[:0] = [str(Path(__file__).resolve().parents[1] / part) for part in ("", "session")]
import desktop_sleep


def fixture():
    bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
    loop = GLib.MainLoop()
    reads = []
    interfaces = Gio.DBusNodeInfo.new_for_xml(f"""
        <node><interface name="{desktop_sleep.MANAGER}">
          <method name="Inhibit"><arg type="s"/><arg type="s"/><arg type="s"/><arg type="s"/>
                                <arg type="h" direction="out"/></method>
          <method name="Signal"><arg type="b"/></method>
          <method name="Held"><arg type="b" direction="out"/></method>
          <signal name="PrepareForSleep"><arg type="b"/></signal>
        </interface></node>""")

    def handle(conn, _sender, path, interface, name, parameters, invocation):
        if name == "Inhibit":
            what, who, _why, mode = parameters.unpack()
            assert (what, who, mode) == ("sleep", "Mainline Shell", "delay")
            reader, writer = os.pipe2(os.O_NONBLOCK | os.O_CLOEXEC)
            reads.append(reader)
            descriptors = Gio.UnixFDList.new()
            handle = descriptors.append(writer)
            os.close(writer)
            invocation.return_value_with_unix_fd_list(GLib.Variant("(h)", (handle,)), descriptors)
        elif name == "Signal":
            conn.emit_signal(None, path, interface, "PrepareForSleep", parameters)
            invocation.return_value(None)
        else:
            try:
                os.read(reads[-1], 1)
                held = False
            except BlockingIOError:
                held = True
            invocation.return_value(GLib.Variant("(b)", (held,)))

    bus.register_object(desktop_sleep.PATH, interfaces.interfaces[0], handle, None, None)
    Gio.bus_own_name_on_connection(bus, desktop_sleep.LOGIN, Gio.BusNameOwnerFlags.NONE,
                                   lambda *_: print("ready", flush=True), lambda *_: loop.quit())
    loop.run()


def exercise():
    bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
    with subprocess.Popen([sys.executable, "-B", __file__, "--fixture"], stdout=subprocess.PIPE, text=True) as mock:
        try:
            assert select.select([mock.stdout], [], [], 4)[0] and mock.stdout.readline().strip() == "ready"
            delay = desktop_sleep.SleepDelay(bus)
            subscription = bus.signal_subscribe(desktop_sleep.LOGIN, desktop_sleep.MANAGER, "PrepareForSleep",
                                                desktop_sleep.PATH, None, Gio.DBusSignalFlags.NONE, delay.prepare)

            def call(name, parameters=None):
                return bus.call_sync(desktop_sleep.LOGIN, desktop_sleep.PATH, desktop_sleep.MANAGER, name,
                                     parameters, None, Gio.DBusCallFlags.NO_AUTO_START, 2000, None)

            def wait_for(expected):
                context = GLib.MainContext.default()
                until = time.monotonic() + 4
                while time.monotonic() < until:
                    while context.iteration(False):
                        pass
                    if call("Held").unpack() == (expected,):
                        return
                    time.sleep(.025)
                raise AssertionError(f"expected inhibitor held = {expected}")

            locked = []
            try:
                delay.acquire()
                wait_for(True)
                with patch.object(desktop_sleep, "lock", side_effect=lambda: locked.append(call("Held").unpack()[0])):
                    call("Signal", GLib.Variant("(b)", (True,)))
                    wait_for(False)
                    assert locked == [True], locked
                    call("Signal", GLib.Variant("(b)", (False,)))
                    wait_for(True)
                delay.close()
                wait_for(False)
            finally:
                delay.close()
                bus.signal_unsubscribe(subscription)
        finally:
            mock.terminate()
            mock.wait(timeout=4)
    print("PASS desktop locker runs while the private logind delays sleep and reacquires on resume")


if __name__ == "__main__":
    if sys.argv[1:] == ["--fixture"]:
        fixture()
    else:
        start_private_test()
        exercise()
