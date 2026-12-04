#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Wayland session state, persistent monitor identities and the edge gesture."""

from collections import Counter
from copy import deepcopy
from dataclasses import dataclass
import json
import math
import os
from pathlib import Path
import re
import socket
import struct
import subprocess

from common import atomic_json
from display_settings import peer, settings_dir


OUTPUT_NAME = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]*\Z")
TRANSFORMS = ("normal", "90", "180", "270", "flipped", "flipped-90", "flipped-180", "flipped-270")
MODULES = ("clock", "workspaces", "wifi", "bluetooth", "volume", "battery", "notifications", "panel", "power")
# Modules added after a profile was saved appear at their default place,
# unless the profile hides them explicitly.
NEW_MODULES = ("power",)
ZONES = ("left", "center", "right")
DEFAULT_PANEL = {
    "height": 42, "handle": 26, "time": "24h-date", "density": "regular",
    "dock_mode": "always",
    "hold_ms": 450, "dock_mm": 10.0, "overview_mm": 24.0, "px_per_mm": 0.0,
    "motion_ms": 180,
    "left": ["clock"], "center": ["workspaces", "power"], "right": list(MODULES[2:8]),
}
PANEL_NUMBERS = {
    "height": (32, 80), "handle": (20, 52), "hold_ms": (100, 1000),
    "dock_mm": (5, 30), "overview_mm": (10, 70), "px_per_mm": (0, 20), "motion_ms": (0, 450),
}
DEFAULT_PINS = ["files", "browser", "terminal", "player", "settings"]
IPC_HEADER = struct.Struct("<6sII")
IPC_TYPES = {"command": 0, "get_workspaces": 1, "get_outputs": 3, "get_tree": 4, "send_tick": 10}


def receive(connection, count):
    data = bytearray()
    while len(data) < count:
        part = connection.recv(count - len(data))
        if not part:
            raise OSError("Sway closed its IPC socket")
        data.extend(part)
    return data


class Sway:
    def __init__(self):
        wayland = os.environ.get("WAYLAND_DISPLAY", "wayland-0")
        self.ipc = os.environ["SWAYSOCK"]
        self.owner = peer(Path(os.environ["XDG_RUNTIME_DIR"]) / wayland)
        if self.owner[1] != os.getuid() or peer(self.ipc) != self.owner:
            raise ValueError("The desktop requires the Sway IPC socket for this Wayland display")

    def request(self, kind, message=""):
        body = message.encode("utf-8")
        number = IPC_TYPES[kind]
        with socket.socket(socket.AF_UNIX) as connection:
            connection.settimeout(1)
            connection.connect(self.ipc)
            owner = struct.unpack("3i", connection.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))[:2]
            if owner != self.owner:
                raise ValueError("The compositor instance changed")
            connection.sendall(IPC_HEADER.pack(b"i3-ipc", len(body), number) + body)
            magic, size, reply_type = IPC_HEADER.unpack(receive(connection, IPC_HEADER.size))
            if magic != b"i3-ipc" or reply_type != number or size > 32 * 1024 * 1024:
                raise ValueError("Invalid Sway IPC response")
            return json.loads(receive(connection, size))

    def command(self, command):
        results = self.request("command", command)
        for result in results:
            if not result.get("success"):
                raise ValueError(result.get("error") or "Sway declined the action")


class WaylandDesktop:
    def __init__(self):
        libdir = Path(os.environ.get("MAINLINE_SHELL_LIBDIR", "/usr/lib/mainline-shell"))
        self.control = libdir / "mainline-desktop-control"
        self.supports_snap = False
        self.display_changes_deferred = False

    def snapshot(self):
        result = subprocess.run([self.control, "state"], capture_output=True, timeout=1, check=True)
        state = json.loads(result.stdout)
        self.supports_snap = state.get("snap_supported", False)
        workspaces = [dict(item, name=str(item["num"])) for item in state.get("workspaces", [])]
        # Snap-capable desktops report workspaces on each enabled output while
        # unlocked. The lock omits them and rejects output configuration.
        self.display_changes_deferred = self.supports_snap and not workspaces
        windows = [Window(item["id"], item["pid"], item["title"], item["app"], item["output"],
                          str(item.get("workspace", "")),
                          item["focused"], int(item["fullscreen"]), True, item["hidden"],
                          tuple(item["rect"][key] for key in ("x", "y", "width", "height")),
                          item.get("workspace_active", True), maximized=item.get("maximized", False),
                          snap=item.get("snap", ""))
                   for item in state["windows"]]
        front = {}
        for window in windows:
            if window.output and not window.hidden and window.workspace_active:
                front.setdefault(window.output, window)
        fullscreen = {output for output, window in front.items() if window.fullscreen}
        return state["outputs"], workspaces, windows, fullscreen

    def focus(self, output):
        self.command("focus-output", output)

    def window(self, window, change, output=None):
        self.command("window", str(window.id), change, output or "")

    def select_workspace(self, output, number):
        self.command("workspace", output, str(number))

    def move_workspace(self, window, number):
        self.command("move-workspace", str(window.id), str(number))

    def command(self, *args):
        subprocess.run([self.control, *args], capture_output=True, timeout=1, check=True)

    def apply_display_profiles(self, changes):
        if not changes:
            return set()
        modes = {}
        if any("mode" in fields for fields in changes.values()):
            result = subprocess.run(["wlr-randr", "--json"], capture_output=True, timeout=2, check=True)
            for output in json.loads(result.stdout):
                modes[output["name"]] = {(mode["width"], mode["height"], round(mode["refresh"] * 1000))
                                         for mode in output["modes"]}
        arguments = []
        unavailable = set()
        for name, fields in changes.items():
            options = []
            if "mode" in fields:
                if fields["mode"] in modes.get(name, ()):
                    width, height, refresh = fields["mode"]
                    options.extend(("--mode", f"{width}x{height}@{refresh/1000:.3f}Hz"))
                else:
                    unavailable.add(name)
            if "scale" in fields:
                options.extend(("--scale", f"{fields['scale']:.5f}"))
            if "transform" in fields:
                options.extend(("--transform", fields["transform"]))
            if "position" in fields:
                x, y = fields["position"]
                options.extend(("--pos", f"{x},{y}"))
            if options:
                arguments.extend(("--output", name, *options))
        if arguments:
            subprocess.run(["wlr-randr", *arguments], capture_output=True, timeout=2, check=True)
        return unavailable


def hardware_name(value):
    value = " ".join(str(value or "").split()).casefold()
    return value if value not in ("", "unknown", "none", "unspecified", "0", "0x00000000") else ""


def output_identities(outputs, port_bound=()):
    """Use EDID identity when unique, and remember ambiguous identities across disconnects."""
    names = {item["name"]: tuple(hardware_name(item.get(field)) for field in ("make", "model", "serial"))
             for item in outputs if not item.get("non_desktop")}
    counts = Counter(names.values())
    ambiguous = set(port_bound)
    for fields, count in counts.items():
        if count > 1:
            ambiguous.add(json.dumps(fields, ensure_ascii=False))
    keys = {}
    for name, fields in names.items():
        hardware = json.dumps(fields, ensure_ascii=False)
        if not any(fields) or hardware in ambiguous:
            keys[name] = f"connector:{name}:{hardware}"
        else:
            keys[name] = "monitor:" + hardware
    return keys, ambiguous


@dataclass(frozen=True)
class Window:
    id: int
    pid: int | None
    title: str
    app: str
    output: str
    workspace: str
    focused: bool
    fullscreen: int
    floating: bool
    hidden: bool
    rect: tuple[int, int, int, int]
    workspace_active: bool = True
    maximized: bool = False
    snap: str = ""


def windows_in(root, previous=()):
    last_output = {entry.id: entry.output for entry in previous}
    windows = []
    fullscreen = set()

    def visit(node, output="", workspace="", floating=False, visible=False):
        kind = node.get("type")
        if kind == "output":
            output = node.get("name", "")
        elif kind == "workspace":
            workspace = node.get("name", "")
        if kind != "workspace" and node.get("fullscreen_mode") == 2:
            fullscreen.add("*")
        elif kind != "workspace" and visible and node.get("fullscreen_mode") == 1:
            fullscreen.add(output)
        window_id = node.get("id")
        app = node.get("app_id") or (node.get("window_properties") or {}).get("class", "")
        hidden = output == "__i3" or workspace == "__i3_scratch"
        if type(window_id) is int and (app or node.get("window") or (node.get("pid") and node.get("shell"))):
            rect = node.get("rect", {})
            if hidden:
                output = last_output.get(window_id, "")
            windows.append(Window(window_id, node.get("pid"), node.get("name") or app or "Window", app, output, workspace,
                                  bool(node.get("focused")), node.get("fullscreen_mode", 0), floating, hidden,
                                  tuple(rect.get(prop, 0) for prop in ("x", "y", "width", "height"))))
        for child in node.get("nodes", []):
            visit(child, output, workspace, floating, visible)
        for child in node.get("floating_nodes", []):
            visit(child, output, workspace, True, visible)

    for node in root.get("nodes", []):
        current = node.get("current_workspace")
        output = node.get("name", "")
        for child in node.get("nodes", []):
            visit(child, output, visible=child.get("name") == current)
    if root.get("fullscreen_mode") == 2:
        fullscreen.add("*")
    return windows, fullscreen


def panel_profile(saved):
    result = deepcopy(DEFAULT_PANEL)
    remaining = set(MODULES)
    hidden = saved.get("hidden")
    explicit = isinstance(hidden, list)
    for zone in ZONES:
        items = saved.get(zone, result[zone])
        if not isinstance(items, list):
            items = result[zone]
        if not explicit and zone in saved:
            # A profile from before NEW_MODULES existed: add them at their default place.
            listed = {item for side in ZONES for item in saved.get(side, ()) if isinstance(saved.get(side), list)}
            for item in NEW_MODULES:
                if item not in listed and item in DEFAULT_PANEL[zone]:
                    items = [*items, item]
        result[zone] = []
        for item in items:
            if isinstance(item, str) and item in remaining:
                result[zone].append(item)
                remaining.remove(item)
    result["hidden"] = [item for item in MODULES if item in remaining]
    for field, (low, high) in PANEL_NUMBERS.items():
        value = saved.get(field)
        if type(value) in (int, float) and math.isfinite(value) and low <= value <= high:
            result[field] = value if field.endswith("_mm") or field == "px_per_mm" else round(value)
    result["overview_mm"] = max(result["dock_mm"] + 4, result["overview_mm"])
    for field, options in (("time", ("24h", "24h-date", "12h", "12h-date")),
                           ("density", ("compact", "regular", "large")),
                           ("dock_mode", ("always", "gesture"))):
        if saved.get(field) in options:
            result[field] = saved[field]
    return result


def read_settings(path):
    try:
        with path.open(encoding="utf-8") as source:
            value = json.load(source)
        return value if isinstance(value, dict) else {}
    except (OSError, ValueError):
        return {}


class Profiles:
    def __init__(self):
        self.path = settings_dir() / "desktop.json"
        self.data = read_settings(self.path)

    def keys(self, outputs):
        remembered = self.data.get("port_bound", [])
        keys, ambiguous = output_identities(outputs, (key for key in remembered if isinstance(key, str)))
        if ambiguous and sorted(ambiguous) != remembered:
            self.write(port_bound=sorted(ambiguous))
        return keys

    def panel(self, identity):
        specific = self.data.get("panels", {}).get(identity, {})
        return panel_profile({**self.data.get("panel_defaults", {}), **specific})

    def set_panel(self, identity, value, all_outputs):
        if all_outputs:
            self.write(panel_defaults=panel_profile(value), panels={})
        else:
            panels = self.data.get("panels", {}) | {identity: panel_profile(value)}
            self.write(panels=panels)

    def pins(self):
        result = self.data.get("pins", DEFAULT_PINS)
        return list(dict.fromkeys(item for item in result if isinstance(item, str)))

    def write(self, **changes):
        updated = read_settings(self.path) | changes
        atomic_json(self.path, updated)
        self.data = updated

    def save_layout(self, outputs, keys):
        displays = self.data.get("displays", {}).copy()
        for output in outputs:
            if output.get("active") and output["name"] in keys:
                displays[keys[output["name"]]] = {
                    "scale": output["scale"], "transform": output["transform"],
                    "position": [output["rect"]["x"], output["rect"]["y"]],
                    "mode": mode_tuple(output.get("current_mode")),
                }
        self.write(displays=displays)

    def save_rotation(self, output, identity, transform):
        displays = read_settings(self.path).get("displays", {}).copy()
        fallback = {"scale": output["scale"], "position": [output["rect"]["x"], output["rect"]["y"]],
                    "mode": mode_tuple(output.get("current_mode"))}
        displays[identity] = displays.get(identity, fallback) | {"transform": transform}
        self.write(displays=displays)

    def display_changes(self, output, identity):
        displays = self.data.get("displays")
        record = displays.get(identity) if isinstance(displays, dict) else None
        if not isinstance(record, dict) or not OUTPUT_NAME.fullmatch(output["name"]):
            return {}
        fields = {}
        mode = record.get("mode")
        if (isinstance(mode, (list, tuple)) and len(mode) == 3 and all(type(value) is int for value in mode)
                and 0 < mode[0] <= 8192 and 0 < mode[1] <= 8192 and 0 <= mode[2] <= 1000000
                and tuple(mode) != mode_tuple(output.get("current_mode"))):
            fields["mode"] = tuple(mode)
        scale = record.get("scale")
        if type(scale) in (float, int) and 0.5 <= scale <= 5 and not math.isclose(output["scale"], scale, abs_tol=.001):
            fields["scale"] = scale
        transform = record.get("transform")
        if transform in TRANSFORMS and transform != output["transform"]:
            fields["transform"] = transform
        position = record.get("position")
        if (isinstance(position, list) and len(position) == 2
                and all(type(value) is int and -32768 <= value <= 32768 for value in position)
                and position != [output["rect"]["x"], output["rect"]["y"]]):
            fields["position"] = position
        return fields

    def display_command(self, output, identity):
        fields = self.display_changes(output, identity)
        parts = []
        mode = fields.get("mode")
        if mode and mode in map(mode_tuple, output.get("modes", [])):
            parts.append(f"mode {mode[0]}x{mode[1]}@{mode[2]/1000:.3f}Hz")
        if "scale" in fields:
            parts.append(f"scale {fields['scale']:.5f}")
        if "transform" in fields:
            parts.append(f"transform {fields['transform']}")
        if "position" in fields:
            x, y = fields["position"]
            parts.append(f"position {x} {y}")
        return f"output {output['name']} " + " ".join(parts) if parts else None


def mode_tuple(mode):
    return tuple(mode.get(field) for field in ("width", "height", "refresh")) if mode else ()


def placement(sway, pid, action, previous=None):
    windows, _ = windows_in(sway.request("get_tree"))
    candidates = [window for window in windows if window.pid == pid and window.app.startswith("org.dodaskot.MainlineShell.")]
    if len(candidates) != 1:
        raise ValueError("The compositor no longer has this Mainline window")
    window = candidates[0]
    selector = f"[con_id={window.id}]"
    if action == "minimize":
        sway.command(f"{selector} move scratchpad")
        return previous
    workspace = next((ws for ws in sway.request("get_workspaces") if ws["name"] == window.workspace), None)
    if workspace is None or window.hidden or window.fullscreen:
        raise ValueError("The workspace is unavailable for changing this window's size")
    area = workspace["rect"]
    x, y, width, height = (area[key] for key in ("x", "y", "width", "height"))
    if previous is None:
        restore = (window.output, window.rect, window.floating)
    else:
        old_output, saved, old_floating = previous
        old_x, old_y, old_width, old_height = saved
        width, height = min(width, old_width), min(height, old_height)
        if old_output == window.output:
            x = max(x, min(old_x, area["x"] + area["width"] - width))
            y = max(y, min(old_y, area["y"] + area["height"] - height))
        else:
            x += (area["width"] - width) // 2
            y += (area["height"] - height) // 2
        restore = None
        if not old_floating:
            sway.command(f"{selector} floating disable")
            return restore
    sway.command(f"{selector} floating enable, resize set width {width} px height {height} px, move absolute position {x} px {y} px")
    return restore


class DockGesture:
    """Track one edge contact against local logical distances and a monotonic clock."""

    def __init__(self, profile):
        dots = profile["px_per_mm"] or 96 / 25.4
        self.dock = profile["dock_mm"] * dots
        self.overview = profile["overview_mm"] * dots
        self.hold = profile["hold_ms"] / 1000
        self.slop = max(4, dots * 1.7)
        self.still = None
        self.anchor = 0
        self.lift = 0
        self.cancelled = False
        self.overview_armed = False

    def update(self, x, y, now):
        if self.cancelled:
            return
        lift = -y
        if lift < -self.slop or (abs(x) > self.slop * 2 and abs(x) > max(lift, 0)):
            self.cancelled = True
            return
        self.lift = max(0, lift)
        if lift >= self.overview:
            self.overview_armed = True
        elif lift < self.overview - self.slop:
            self.overview_armed = False
        if lift < self.dock:
            self.still = None
        elif self.still is None or abs(lift - self.anchor) > self.slop:
            self.still = now
            self.anchor = lift

    def state(self, now):
        if self.cancelled:
            return None
        if self.overview_armed:
            return "overview"
        if self.still is not None and now - self.still >= self.hold:
            return "dock"
        return None

    def progress(self):
        return 0 if self.cancelled else min(1.0, self.lift / self.dock)
