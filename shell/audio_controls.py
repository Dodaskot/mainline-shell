#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Playback controls using Mainline's native PipeWire client."""
import json
import os
from pathlib import Path
import subprocess

MAX_OUTPUTS = 16
MAX_STREAMS = 24


def audio_helper():
    helper = Path(os.environ.get("MAINLINE_SHELL_LIBDIR", "/usr/lib/mainline-shell")) / "mainline-shell-audio"
    if not helper.is_file():
        source = Path(__file__).resolve().parent.parent / "ui/mainline-shell-audio"
        if source.is_file():
            return source
    return helper


class AudioControls:
    @staticmethod
    def request(*args):
        process = subprocess.run([audio_helper(), *args], capture_output=True, text=True, timeout=4)
        if process.returncode == 2:
            raise ValueError(process.stderr.strip() or "Invalid audio action")
        process.check_returncode()
        return process.stdout

    def snapshot(self):
        state = json.loads(self.request("snapshot"))
        state["outputs"].sort(key=lambda port: (not port["selected"], port["name"].casefold(), int(port["id"])))
        state["rows"].sort(key=lambda port: (port["name"].casefold(), int(port["id"])))
        return {"sound": state["sound"], "outputs": state["outputs"][:MAX_OUTPUTS], "rows": state["rows"][:MAX_STREAMS]}

    def inventory(self):
        state = self.snapshot()
        return state["outputs"], state["rows"]

    def sound(self):
        return self.snapshot()["sound"]

    def change(self, words):
        if len(words) < 3 or words[0] not in ("output", "stream", "mute"):
            raise ValueError("Invalid audio action")
        # The native client validates the serial and media class in the same
        # PipeWire connection that performs the mutation.
        self.request(*words)

    def set_master(self, percent):
        self.request("master-volume", str(percent))

    def mute_master(self, muted):
        self.request("master-mute", "1" if muted else "0")
