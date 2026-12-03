#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Output and application playback controls for the desktop's PipeWire panel."""
import json
import os
import re
import subprocess


NODE = "PipeWire:Interface:Node"
MAX_OUTPUTS = 16
MAX_STREAMS = 24
VOLUME = re.compile(r"Volume: ([0-9.]+)( \[MUTED\])?")


def volume(value):
    match = VOLUME.fullmatch(value)
    if match:
        return {"percent": round(float(match[1]) * 100), "muted": bool(match[2])}
    return None


class AudioControls:
    def __init__(self, wpctl):
        self.wpctl = wpctl

    @staticmethod
    def graph():
        return json.loads(subprocess.run(["pw-dump", "--no-colors"], env=dict(os.environ, LC_ALL="C"),
                                         capture_output=True, check=True, text=True, timeout=2).stdout)

    def inventory(self):
        outputs, streams = [], []
        default = None
        for obj in self.graph():
            if obj.get("props", {}).get("metadata.name") == "default":
                for entry in obj.get("metadata", ()):
                    if entry.get("subject") == 0 and entry.get("key") == "default.audio.sink":
                        value = entry.get("value", {})
                        if isinstance(value, str):
                            value = json.loads(value)
                        if isinstance(value, dict):
                            default = value.get("name")
                continue
            if obj.get("type") != NODE:
                continue
            props = obj.get("info", {}).get("props", {})
            identifier, serial = str(obj.get("id", "")), str(props.get("object.serial", ""))
            if not (identifier.isdecimal() and serial.isdecimal()):
                continue
            node = props.get("node.name", "")
            port = {"id": identifier, "serial": serial}
            match props.get("media.class"):
                case "Audio/Sink":
                    port["name"] = props.get("node.description") or props.get("node.nick") or node
                    if port["name"]:
                        outputs.append((node, port))
                case "Stream/Output/Audio":
                    port["name"] = props.get("application.name") or props.get("application.process.binary") or node
                    if port["name"]:
                        streams.append(port)
        outputs = [{**port, "selected": node == default} for node, port in outputs]
        outputs.sort(key=lambda port: (not port["selected"], port["name"].casefold(), int(port["id"])))
        streams.sort(key=lambda port: (port["name"].casefold(), int(port["id"])))
        return outputs, streams

    def snapshot(self):
        outputs, streams = self.inventory()
        rows = []
        for stream in streams[:MAX_STREAMS]:
            try:
                level = volume(self.wpctl("get-volume", stream["id"]))
            except subprocess.CalledProcessError:
                continue  # The application stopped playing during this read.
            if level is not None:
                rows.append(dict(stream, **level))
        return {"outputs": outputs[:MAX_OUTPUTS], "rows": rows}

    def change(self, words):
        action, identifier, serial, *values = words
        outputs, streams = self.inventory()
        nodes = outputs if action == "output" else streams
        if not any((port["id"], port["serial"]) == (identifier, serial) for port in nodes):
            raise ValueError("The selected audio node changed")
        if action == "output" and not values:
            self.wpctl("set-default", identifier)
        elif action == "stream" and len(values) == 1 and values[0].isdecimal() and 0 <= int(values[0]) <= 100:
            self.wpctl("set-volume", identifier, values[0] + "%")
        elif action == "mute" and values in (["0"], ["1"]):
            self.wpctl("set-mute", identifier, values[0])
        else:
            raise ValueError("Invalid audio action")
