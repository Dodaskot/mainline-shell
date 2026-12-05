#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Hold logind's power-key inhibitor for exactly the compositor login."""
import os
import signal
import subprocess
import sys

from gi.repository import Gio, GLib


def acquire():
    bus = Gio.bus_get_sync(Gio.BusType.SYSTEM, None)
    reply, fds = bus.call_with_unix_fd_list_sync(
        'org.freedesktop.login1', '/org/freedesktop/login1',
        'org.freedesktop.login1.Manager', 'Inhibit',
        GLib.Variant('(ssss)', ('handle-power-key', 'Mainline Shell',
                                'Lock the mobile session on a short power-button press', 'block')),
        GLib.VariantType.new('(h)'), Gio.DBusCallFlags.NONE, 5000, None, None)
    return fds.get(reply.unpack()[0])


def main(args):
    if not args:
        return 2
    try:
        fd = acquire()
    except (GLib.Error, OSError) as error:
        print('Mainline Shell: logind power-key inhibitor denied:', error, file=sys.stderr)
        return 1
    child = None
    pending = []

    def forward(signum, _frame):
        if child is None:
            pending.append(signum)
        elif child.poll() is None:
            try:
                child.send_signal(signum)
            except ProcessLookupError:
                pass

    previous = {sig: signal.signal(sig, forward) for sig in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP)}
    try:
        child = subprocess.Popen(args, env=dict(os.environ, MAINLINE_SHELL_MOBILE_POWER_BUTTON_LOCK='1'))
        for sig in pending:
            forward(sig, None)
        code = child.wait()
        return code if code >= 0 else 128-code
    except OSError as error:
        print('Mainline Shell:', error, file=sys.stderr)
        return 1
    finally:
        os.close(fd)
        for sig, handler in previous.items():
            signal.signal(sig, handler)


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
