# SPDX-License-Identifier: MIT
"""Control the on-screen keyboard belonging to this session."""
import json
import os
from pathlib import Path
import signal
import subprocess

from gi.repository import GLib


def focused(node):
    if node.get('focused') and node.get('type') in ('con', 'floating_con'):
        return node
    for child in node.get('nodes', []) + node.get('floating_nodes', []):
        result = focused(child)
        if result:
            return result
    return None


class Keyboard:
    def __init__(self, visibility_changed=None, *, direct=False):
        self.direct = direct
        self.process = None
        self.fullscreen = None
        self.shown = False
        self.visibility_changed = visibility_changed
        libdir = Path(os.environ.get('MAINLINE_SHELL_LIBDIR') or Path(__file__).parent)
        built_in = libdir / 'mainline-shell-keyboard'
        self.executable = built_in if (os.environ.get('MAINLINE_SHELL_SESSION') == '1'
                                       and os.access(built_in, os.X_OK)) else None

    def reserve(self, visible):
        changed = visible != self.shown
        self.shown = visible
        # The input method uses the compositor top layer. Make room for it on
        # a fullscreen app and restore that exact window when it goes away.
        if self.direct:
            if changed and self.visibility_changed:
                self.visibility_changed()
            return
        if visible and not self.fullscreen:
            tree = subprocess.run(['swaymsg', '-r', '-t', 'get_tree'], capture_output=True)
            if tree.returncode:
                return
            window = focused(json.loads(tree.stdout))
            if window and window.get('fullscreen_mode'):
                ident, mode = window['id'], window['fullscreen_mode']
                if subprocess.run(['swaymsg', '-q', f'[con_id={ident}] fullscreen disable']).returncode == 0:
                    self.fullscreen = ident, mode
        elif not visible and self.fullscreen:
            ident, mode = self.fullscreen
            self.fullscreen = None
            suffix = ' global' if mode == 2 else ''
            subprocess.run(['swaymsg', '-q', f'[con_id={ident}] fullscreen enable{suffix}'])
        if changed and self.visibility_changed:
            self.visibility_changed()

    def set_visible(self, visible):
        if not self.executable:
            return
        if visible and (self.process is None or self.process.poll() is not None):
            self.process = subprocess.Popen([self.executable])
            GLib.timeout_add(250, self.check_process, self.process)
        elif not visible and self.process and self.process.poll() is None:
            self.process.terminate()
            self.process.wait()
        self.reserve(visible)

    def preferences_changed(self):
        if self.process and self.process.poll() is None:
            self.process.send_signal(signal.SIGUSR1)

    def check_process(self, child):
        if child is not self.process:
            return False
        if child.poll() is None:
            return True
        self.reserve(False)
        return False

    def close(self):
        self.reserve(False)
        if self.process and self.process.poll() is None:
            self.process.terminate()
            self.process.wait()
