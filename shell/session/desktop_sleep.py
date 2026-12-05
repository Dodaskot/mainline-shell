# SPDX-License-Identifier: MIT
"""Lock the native desktop before releasing logind's sleep delay."""
import os
import signal
import sys

from gi.repository import Gio, GLib

from common import ShellError
from locker import lock


LOGIN = "org.freedesktop.login1"
MANAGER = LOGIN + ".Manager"
PATH = "/org/freedesktop/login1"


class SleepDelay:
    def __init__(self, bus):
        self.bus = bus
        self.inhibitor = None

    def acquire(self):
        if self.inhibitor is not None:
            return
        try:
            reply, descriptors = self.bus.call_with_unix_fd_list_sync(
                LOGIN, PATH, MANAGER, "Inhibit",
                GLib.Variant("(ssss)", ("sleep", "Mainline Shell", "Lock the desktop before sleep", "delay")),
                GLib.VariantType.new("(h)"), Gio.DBusCallFlags.NO_AUTO_START, 2000, None, None)
            self.inhibitor = descriptors.get(reply.unpack()[0])
        except (GLib.Error, OSError) as error:
            print(f"Mainline Shell sleep delay: {error}", file=sys.stderr)

    def close(self):
        if self.inhibitor is not None:
            os.close(self.inhibitor)
            self.inhibitor = None

    def lock_requested(self, *_):
        try:
            lock()
        except (ShellError, OSError) as error:
            print(f"Mainline Shell could not acknowledge session lock: {error}", file=sys.stderr)

    def prepare(self, _bus, _sender, _path, _interface, _member, parameters):
        preparing, = parameters.unpack()
        if not preparing:
            self.acquire()
        elif self.inhibitor is not None:
            try:
                lock()
            except (ShellError, OSError) as error:
                print(f"Mainline Shell could not lock before sleep: {error}", file=sys.stderr)
            finally:
                self.close()


def main():
    try:
        bus = Gio.bus_get_sync(Gio.BusType.SYSTEM, None)
    except GLib.Error as error:
        print(f"Mainline Shell sleep delay: {error}", file=sys.stderr)
        return
    delay = SleepDelay(bus)
    watch = Gio.bus_watch_name_on_connection(bus, LOGIN, Gio.BusNameWatcherFlags.NONE,
                                            lambda *_: delay.acquire(), lambda *_: delay.close())
    subscription = bus.signal_subscribe(LOGIN, MANAGER, "PrepareForSleep", PATH, None,
                                        Gio.DBusSignalFlags.NONE, delay.prepare)
    lock_subscription = None
    try:
        session, = bus.call_sync(LOGIN, PATH, MANAGER, "GetSessionByPID",
                                 GLib.Variant("(u)", (os.getpid(),)), GLib.VariantType.new("(o)"),
                                 Gio.DBusCallFlags.NO_AUTO_START, 2000, None).unpack()
        lock_subscription = bus.signal_subscribe(LOGIN, LOGIN + ".Session", "Lock", session, None,
                                                 Gio.DBusSignalFlags.NONE, delay.lock_requested)
    except GLib.Error as error:
        print(f"Mainline Shell logind Lock subscription: {error}", file=sys.stderr)
    loop = GLib.MainLoop()
    bus.connect("closed", lambda *_: loop.quit())
    for signum in (signal.SIGINT, signal.SIGTERM):
        GLib.unix_signal_add(GLib.PRIORITY_DEFAULT, signum, lambda: (loop.quit(), GLib.SOURCE_REMOVE)[1])
    try:
        loop.run()
    finally:
        bus.signal_unsubscribe(subscription)
        if lock_subscription is not None:
            bus.signal_unsubscribe(lock_subscription)
        Gio.bus_unwatch_name(watch)
        delay.close()


if __name__ == "__main__":
    main()
