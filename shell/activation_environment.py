#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Publish only named session variables through the D-Bus APIs."""
import argparse
import os
import sys

from gi.repository import Gio, GLib


def update(names, systemd=False):
    environment = {name: os.environ[name] for name in names if name in os.environ}
    bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
    bus.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus",
                  "org.freedesktop.DBus", "UpdateActivationEnvironment",
                  GLib.Variant("(a{ss})", (environment,)), None,
                  Gio.DBusCallFlags.NONE, 4000, None)
    # Do not publish a nested session's environment to the outer user manager.
    if systemd and os.environ.get("MAINLINE_SHELL_NESTED", "0") == "0":
        bus.call_sync("org.freedesktop.systemd1", "/org/freedesktop/systemd1",
                      "org.freedesktop.systemd1.Manager", "SetEnvironment",
                      GLib.Variant("(as)", ([f"{k}={v}" for k, v in environment.items()],)),
                      None, Gio.DBusCallFlags.NO_AUTO_START, 4000, None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--systemd", action="store_true")
    parser.add_argument("names", nargs="+")
    args = parser.parse_args()
    try:
        update(args.names, args.systemd)
    except GLib.Error as error:
        print(f"Session activation environment: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
