#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Own the private mobile control socket, without creating any UI."""
import os
from pathlib import Path
import signal
import socket
import sys

from gi.repository import GLib
from keyboard import Keyboard


class MobileControl:
    def __init__(self, shell_pid, loop):
        self.loop = loop
        self.external_app = False
        self.keyboard = Keyboard(direct=True)
        self.shell_fd = os.pidfd_open(shell_pid)
        self.supervisor_fd = os.pidfd_open(os.getppid())
        self.path = Path(os.environ["MAINLINE_SHELL_MOBILE_CONTROL"])
        self.control = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.control.bind(str(self.path))
        self.control.setblocking(False)
        self.watch = GLib.io_add_watch(self.control.fileno(), GLib.PRIORITY_DEFAULT,
                                       GLib.IO_IN, self.control_event)
        self.shell_watch = GLib.io_add_watch(self.shell_fd, GLib.PRIORITY_DEFAULT,
                                           GLib.IO_IN, self.shell_exited)

    def shell_exited(self, *_):
        self.shell_watch = 0
        self.loop.quit()
        return False

    def control_event(self, *_):
        try:
            message = self.control.recv(64)
        except BlockingIOError:
            return True
        self.dispatch(message)
        return True

    def dispatch(self, message):
        if message == b"keyboard-toggle":
            if self.external_app or self.keyboard.shown:
                self.keyboard.set_visible(not self.keyboard.shown)
        elif message == b"keyboard-hide":
            self.keyboard.set_visible(False)
        elif message == b"preferences-changed":
            self.keyboard.preferences_changed()
        elif message == b"external-app-available":
            self.external_app = True
        elif message == b"external-app-unavailable":
            self.external_app = False
            self.keyboard.set_visible(False)
        elif message == b"logout":
            try:
                signal.pidfd_send_signal(self.supervisor_fd, signal.SIGTERM)
            except ProcessLookupError:
                self.loop.quit()

    def close(self):
        self.keyboard.close()
        if self.shell_watch:
            GLib.source_remove(self.shell_watch)
        GLib.source_remove(self.watch)
        self.control.close()
        self.path.unlink(missing_ok=True)
        os.close(self.shell_fd)
        os.close(self.supervisor_fd)


def main():
    if len(sys.argv) != 2 or os.environ.get("MAINLINE_SHELL_DIRECT") != "1":
        return 2
    loop = GLib.MainLoop()
    control = MobileControl(int(sys.argv[1]), loop)
    for sig in (signal.SIGTERM, signal.SIGINT):
        GLib.unix_signal_add(GLib.PRIORITY_DEFAULT, sig, lambda: (loop.quit(), False)[1])
    try:
        loop.run()
    finally:
        control.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
