#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Coordinate per-output Wayland renderers and session services on the native desktop."""
from collections import deque
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import signal
import socket
import subprocess
import sys
import time

from gi.repository import Gio, GLib

source_dir = Path(__file__).resolve().parent
if not (source_dir / "desktop.py").exists():
    sys.path.insert(0, str(source_dir.parent))

from common import ShellError
from controls import Controls
from desktop import applications, session_capabilities
from desktop_key_editor import KeyEditor
from desktop_state import DEFAULT_PANEL, Profiles, WaylandDesktop, mode_tuple, read_settings
import desktop_system_updates
import desktop_update

BUS_NAME = "org.dodaskot.MainlineShell.Desktop"
BUS_PATH = "/org/dodaskot/MainlineShell/Desktop"
BUS_INTERFACE = Gio.DBusNodeInfo.new_for_xml("""
<node><interface name="org.dodaskot.MainlineShell.Desktop1">
  <method name="Open"><arg name="panel" type="s" direction="in"/></method>
</interface></node>""").interfaces[0]
BUS_PANELS = {"editor", "bindings", "quick", "power", "home", "launcher", "overview", "notifications", "updates", "audio"}
BUILTINS = {"files", "browser", "terminal", "player", "settings", "home"}
DESKTOP_ITEMS = 20
DESKTOP_WIDGETS = ("clock", "volume", "network", "resources")
ERRORS = (OSError, ValueError, KeyError, TypeError, ShellError, GLib.Error, subprocess.SubprocessError)
MAX_PACKET = 128 * 1024


def log(message):
    print(f"mainline-shell: desktop: {message}", file=sys.stderr, flush=True)


class Panel:
    """The coordinator's end of a private socket pair. Each packet is one UTF-8 JSON object."""
    def __init__(self, desktop, name):
        self.desktop = desktop
        self.name = name
        self.dense = desktop.outputs[name]["scale"] >= 1.75
        self.popup_open = False
        self.born = time.monotonic()
        self.last_profile = None
        self.undo_profile = None
        self.key_editor = None
        self.queue = deque()
        self.writer = self.reader = 0
        self.channel, child = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        self.channel.setblocking(False)
        launcher = Gio.SubprocessLauncher.new(Gio.SubprocessFlags.NONE)
        launcher.setenv("MAINLINE_CHROME_FD", "3", True)
        launcher.take_fd(child.detach(), 3)
        try:
            self.process = launcher.spawnv([desktop.shell, "--chrome", name])
        except GLib.Error:
            self.channel.close()
            raise
        finally:
            launcher.close()
        self.reader = GLib.io_add_watch(self.channel.fileno(), GLib.PRIORITY_DEFAULT,
                                        GLib.IO_IN | GLib.IO_HUP | GLib.IO_ERR, self.receive)
        self.process.wait_async(None, self.exited)

    def receive(self, _fd, _condition):
        try:
            packet, _, flags, _ = self.channel.recvmsg(MAX_PACKET)
            if not packet:
                self.reader = 0
                return GLib.SOURCE_REMOVE
            if flags & socket.MSG_TRUNC:
                raise ValueError("renderer packet exceeded the size limit")
            request = json.loads(packet)
            if not isinstance(request, dict):
                raise ValueError("expected a renderer request object")
            self.desktop.request(self, request)
        except BlockingIOError:
            pass
        except (ConnectionResetError, BrokenPipeError):
            self.reader = 0
            return GLib.SOURCE_REMOVE
        except ERRORS as error:
            self.send("error", message=str(error))
            log(error)
        return GLib.SOURCE_CONTINUE

    def send(self, op, **fields):
        if self.channel.fileno() < 0:
            return
        packet = json.dumps({"op": op, **fields}, ensure_ascii=False, separators=(",", ":")).encode()
        if len(packet) > MAX_PACKET:
            raise ValueError("panel message exceeds its size limit")
        self.queue.append(packet)
        if not self.writer and self.flush():
            self.writer = GLib.io_add_watch(self.channel.fileno(), GLib.PRIORITY_DEFAULT,
                                            GLib.IO_OUT | GLib.IO_ERR | GLib.IO_HUP, self.flush)

    def flush(self, *_):
        try:
            while self.queue:
                self.channel.send(self.queue[0])
                self.queue.popleft()
        except BlockingIOError:
            if len(self.queue) < 128:
                return GLib.SOURCE_CONTINUE
            log(f"{self.name}: renderer stopped reading")
            self.process.force_exit()
        except OSError:
            self.queue.clear()
        self.writer = 0
        return GLib.SOURCE_REMOVE

    def close_channel(self):
        for source in (self.reader, self.writer):
            if source:
                GLib.source_remove(source)
        self.reader = self.writer = 0
        self.channel.close()
        self.queue.clear()

    def exited(self, process, result):
        process.wait_finish(result)
        self.close_channel()
        if self.desktop.panels.get(self.name) is self:
            del self.desktop.panels[self.name]
            self.desktop.retry(self.name, time.monotonic() - self.born)

    def stop(self):
        self.close_channel()
        self.process.force_exit()
        self.process.wait(None)


class Desktop:
    def __init__(self, loop):
        self.loop = loop
        self.live = True
        self.locked = False
        self.panels = {}
        self.retries = {}
        self.failures = {}
        self.outputs = {}
        self.keys = {}
        self.applied = {}
        self.waiting_modes = {}
        self.profiles = Profiles()
        self.settings_file = self.profiles.path.with_name("settings.json")
        self.settings = read_settings(self.settings_file)
        self.direct = WaylandDesktop()
        lib = self.direct.control.parent
        self.shell = str(lib.parent.parent / "bin/mainline-shell")
        self.apps = applications()
        self.apps_monitor = Gio.AppInfoMonitor.get()
        self.apps_monitor.connect("changed", self.reload_apps)
        self.worker = ThreadPoolExecutor(max_workers=1, thread_name_prefix="mainline-controls")
        self.updater = ThreadPoolExecutor(max_workers=1, thread_name_prefix="mainline-updates")
        self.controls = Controls()
        self.lock_available = session_capabilities()["external_locker"]
        self.logout_allowed = False
        self.update = {}
        self.update_busy = self.update_error = ""
        self.system_update = {}
        self.system_busy = ""
        self.system_terminal = None
        self.watch = Gio.Subprocess.new([str(self.direct.control), "watch-panels"], Gio.SubprocessFlags.STDOUT_PIPE)
        self.events = Gio.DataInputStream.new(self.watch.get_stdout_pipe())
        self.events.read_line_async(GLib.PRIORITY_DEFAULT, None, self.event)
        self.bus_registration = None
        self.bus_owner = Gio.bus_own_name(Gio.BusType.SESSION, BUS_NAME, Gio.BusNameOwnerFlags.NONE,
                                          self.bus_acquired, None, None)
        GLib.timeout_add_seconds(1, self.refresh)


    def bus_acquired(self, connection, _name):
        self.bus_registration = (connection, connection.register_object(BUS_PATH, BUS_INTERFACE, self.bus_call))

    def bus_call(self, _connection, _sender, _path, _interface, method, parameters, invocation):
        kind, = parameters.unpack()
        if method != "Open" or kind not in BUS_PANELS:
            invocation.return_dbus_error("org.freedesktop.DBus.Error.InvalidArgs", "Unknown desktop panel")
            return
        name = next((o["name"] for o in self.outputs.values() if o.get("focused")), next(iter(self.panels), None))
        if self.locked or name not in self.panels:
            invocation.return_dbus_error("org.freedesktop.DBus.Error.Failed", "No desktop output available")
            return
        self.open(self.panels[name], kind)
        invocation.return_value(None)

    def broadcast(self, op, **fields):
        for panel in self.panels.values():
            panel.send(op, **fields)

    def reload_apps(self, *_):
        self.apps = applications()
        self.broadcast("apps-changed")

    def dismiss_others(self, current):
        for panel in self.panels.values():
            if panel is not current:
                panel.send("dismiss")

    def open(self, panel, kind, **fields):
        self.dismiss_others(panel)
        panel.send("open", kind=kind, **fields)
        if kind == "updates":
            if not self.update:
                self.start_update("check")
            if not self.system_update:
                self.check_system_updates()

    def event(self, stream, result):
        try:
            line, length = stream.read_line_finish_utf8(result)
            if not length:
                self.loop.quit()
                return
            event = json.loads(line)
            if "outputs" in event:
                self.outputs = {o["name"]: o for o in event["outputs"] if o.get("active") and not o.get("non_desktop")}
                locked = bool(event["locked"])
                if locked and not self.locked:
                    self.broadcast("dismiss")
                self.locked = locked
                self.logout_allowed = bool(self.outputs) and not locked
                self.reconcile()
            elif not self.locked and (panel := self.panels.get(event.get("output"))):
                action = event.get("action")
                if action == "dismiss-popup":
                    panel.send("dismiss")
                elif action == "terminal":
                    self.launch(panel, "terminal")
                elif action == "window-menu":
                    self.open(panel, action, id=event["id"], x=event["x"], y=event["y"], toggle=True)
                elif action == "dock" or action in BUS_PANELS or action == "settings":
                    self.open(panel, "editor" if action == "settings" else action, toggle=True)
        except ERRORS as error:
            log(error)
        if self.live:
            stream.read_line_async(GLib.PRIORITY_DEFAULT, None, self.event)

    def reconcile(self):
        self.keys = self.profiles.keys(list(self.outputs.values()))
        for name in self.panels.keys() - self.outputs.keys():
            self.panels.pop(name).stop()
        for name in self.retries.keys() - self.outputs.keys():
            GLib.source_remove(self.retries.pop(name))
        for mapping in (self.failures, self.applied, self.waiting_modes):
            for name in mapping.keys() - self.outputs.keys():
                del mapping[name]
        if not self.locked:
            try:
                self.restore_layout()
            except ERRORS as error:
                log(f"Could not restore display layout: {error}")
        for name, output in self.outputs.items():
            panel = self.panels.get(name)
            # Density is chosen before allocating a renderer canvas. Keep an open
            # editor (and its draft) until dismissal, then replace just this output.
            if (panel and not panel.popup_open and not os.environ.get("MAINLINE_SHELL_CANVAS_DENSITY")
                    and panel.dense != (output["scale"] >= 1.75)):
                self.panels.pop(name).stop()
            if name not in self.panels and name not in self.retries:
                self.spawn(name)
            if name in self.panels:
                self.send_profile(self.panels[name])

    def spawn(self, name):
        try:
            panel = self.panels[name] = Panel(self, name)
            self.send_profile(panel)
            self.send_update(panel)
        except ERRORS as error:
            log(f"{name}: {error}")
            self.retry(name)

    def retry(self, name, lifetime=0):
        if not self.live or name not in self.outputs or name in self.retries:
            return
        failures = 0 if lifetime > 30 else self.failures.get(name, 0) + 1
        self.failures[name] = failures
        def restart():
            self.retries.pop(name, None)
            if self.live and name in self.outputs and name not in self.panels:
                self.spawn(name)
            return GLib.SOURCE_REMOVE
        self.retries[name] = GLib.timeout_add(min(8000, 150 * 2 ** min(failures, 6)), restart)

    def restore_layout(self):
        pending = {name: identity for name, identity in self.keys.items() if self.applied.get(name) != identity}
        changes = {name: fields for name, identity in pending.items()
                   if (fields := self.profiles.display_changes(self.outputs[name], identity))}
        waiting = self.direct.apply_display_profiles(changes)
        for name, identity in pending.items():
            self.applied[name] = identity
            self.waiting_modes.pop(name, None)
            if name in waiting:
                self.waiting_modes[name] = (identity, mode_tuple(self.outputs[name].get("current_mode")), changes[name]["mode"])

    def send_profile(self, panel):
        identity = self.keys[panel.name]
        fields = dict(profile=self.profiles.panel(identity), defaults=DEFAULT_PANEL, pins=self.profiles.pins(),
                      settings=self.settings, lock_available=self.lock_available, logout_allowed=self.logout_allowed,
                      displays=[{k: o[k] for k in ("name", "model", "transform")} for o in self.outputs.values()])
        if fields != panel.last_profile:
            panel.send("profile", **fields)
            panel.last_profile = fields

    def desktop_items(self, panel):
        stored = self.profiles.data.get("desktop_items", {})
        items = stored.get(self.keys[panel.name], []) if isinstance(stored, dict) else []
        return [item for item in items[:DESKTOP_ITEMS] if isinstance(item, dict) and isinstance(item.get("id"), str)
                and len(item["id"]) < 248] if isinstance(items, list) else []

    def widget_definitions(self):
        path = self.profiles.path.with_name("desktop-widgets.json")
        try:
            with path.open(encoding="utf-8") as source:
                data = source.read(16385)
            raw = json.loads(data) if len(data) <= 16384 else {}
        except (OSError, ValueError):
            return {}
        if not isinstance(raw, dict):
            return {}
        return {key: {field: value[field][:100] for field in ("title", "value", "detail") if isinstance(value.get(field), str)}
                for key, value in list(raw.items())[:DESKTOP_ITEMS] if isinstance(value, dict) and
                0 < len(key) <= 48 and key not in DESKTOP_WIDGETS and
                all(ch.isascii() and (ch.isalnum() or ch in "-_") for ch in key) and
                isinstance(value.get("title"), str) and value["title"].strip()}

    def send_desktop_items(self, panel, widgets):
        items = []
        for item in self.desktop_items(panel):
            kind, _, key = item["id"].partition(":")
            if kind == "widget":
                if key not in widgets and key not in DESKTOP_WIDGETS:
                    continue
                items.append(item | widgets.get(key, {}))
            elif kind == "app" and (key in BUILTINS or key in self.apps):
                items.append(item)
        packet = (items, widgets)
        if getattr(panel, "desktop_catalog", None) != packet:
            panel.send("desktop-items", items=items, widgets=widgets)
            panel.desktop_catalog = packet

    def refresh(self):
        try:
            settings = read_settings(self.settings_file)
            data = read_settings(self.profiles.path)
            if settings != self.settings or data != self.profiles.data:
                if settings != self.settings:
                    self.direct.command("reload-decoration-theme")
                self.settings = settings
                self.profiles.data = data
                self.reconcile()
            widgets = self.widget_definitions()
            for panel in self.panels.values():
                if panel.name in self.keys:
                    self.send_desktop_items(panel, widgets)
            if not self.locked and self.waiting_modes:
                changes = {}
                for name, (identity, fallback, mode) in list(self.waiting_modes.items()):
                    output = self.outputs[name]
                    if (identity == self.keys.get(name) and mode_tuple(output.get("current_mode")) == fallback and
                            self.profiles.display_changes(output, identity).get("mode") == mode):
                        changes[name] = {"mode": mode}
                    else:
                        del self.waiting_modes[name]
                waiting = self.direct.apply_display_profiles(changes)
                for name in changes.keys() - waiting:
                    del self.waiting_modes[name]
        except ERRORS as error:
            log(error)
        return GLib.SOURCE_CONTINUE

    def launch(self, panel, key):
        if key == "home":
            self.open(panel, "home", toggle=True)
            return
        self.direct.focus(panel.name)
        if key in BUILTINS or key in {"settings-displays", "settings-wallpaper"}:
            args = [self.shell, "--desktop-page", key]
            subprocess.Popen(args, stdin=subprocess.DEVNULL, start_new_session=True)
        elif key in self.apps:
            if not self.apps[key].launch([], None):
                raise OSError("Could not launch the desktop application")
        else:
            raise ValueError("Application is no longer available")
        panel.send("dismiss")

    def background(self, pool, work, finish):
        future = pool.submit(work)
        def complete():
            if self.live:
                finish(future)
            return GLib.SOURCE_REMOVE
        future.add_done_callback(lambda _: GLib.idle_add(complete))

    def power(self, panel, value):
        if value == "lock":
            subprocess.Popen([self.shell, "--lock"], stdin=subprocess.DEVNULL, start_new_session=True)
            panel.send("dismiss")
            return
        choices = {"suspend": ["sleep", "suspend"], "logout": ["power", "logout"],
                   "reboot": ["power", "restart"], "restart": ["power", "restart"],
                   "poweroff": ["power", "off"], "off": ["power", "off"]}
        if value not in choices:
            raise ValueError("Unknown power action")
        def done(future):
            try:
                future.result()
                panel.send("dismiss")
            except ERRORS as error:
                panel.send("error", message=str(error))
        self.background(self.worker, lambda: self.controls.change(choices[value]), done)

    def send_update(self, panel):
        panel.send("updates", update=self.update, busy=self.update_busy, error=self.update_error,
                   system=self.system_update, system_busy=self.system_busy)

    def send_all_updates(self):
        for panel in self.panels.values():
            self.send_update(panel)

    def check_system_updates(self):
        if self.system_busy:
            return
        self.system_busy = "check"
        self.send_all_updates()

        def done(future):
            self.system_busy = ""
            try:
                self.system_update = future.result()
            except ERRORS as error:
                self.system_update = {"state": "error", "error": str(error)[:350]}
            self.send_all_updates()

        self.background(self.updater, desktop_system_updates.check, done)

    def start_system_update(self, panel):
        if self.system_busy or self.update_busy == "install" or not self.system_update.get("can_install"):
            return
        try:
            self.direct.focus(panel.name)
            runner = str(Path(desktop_system_updates.__file__).resolve())
            self.system_terminal = subprocess.Popen([self.shell, "--desktop-page", "terminal"],
                env=dict(os.environ, SHELL=runner), stdin=subprocess.DEVNULL, start_new_session=True)
        except OSError as error:
            self.system_update = dict(self.system_update, state="error", error=str(error)[:350])
            self.send_all_updates()
            return
        self.system_busy = "terminal"
        self.send_all_updates()
        GLib.timeout_add_seconds(1, self.poll_system_terminal)

    def poll_system_terminal(self):
        if self.system_terminal.poll() is None:
            return GLib.SOURCE_CONTINUE
        self.system_terminal = None
        self.system_busy = ""
        self.check_system_updates()
        return GLib.SOURCE_REMOVE

    def start_update(self, operation):
        if self.update_busy or operation not in {"check", "install"}:
            return
        if operation == "install" and (self.update.get("state") != "available" or self.system_busy == "terminal"):
            return
        self.update_busy, self.update_error = operation, ""
        for panel in self.panels.values():
            self.send_update(panel)
        version = self.update.get("latest", "")
        def work():
            return desktop_update.check() if operation == "check" else desktop_update.install(expected_version=version)
        def done(future):
            self.update_busy = ""
            try:
                self.update = future.result()
            except (desktop_update.UpdateError, OSError, ValueError, subprocess.SubprocessError) as error:
                self.update, self.update_error = {}, str(error)
            for panel in self.panels.values():
                self.send_update(panel)
        self.background(self.updater, work, done)

    def bindings(self, panel, command=None):
        if panel.key_editor is None or command is None:
            panel.key_editor = KeyEditor()
        feedback = ""
        if command is not None:
            try:
                feedback = panel.key_editor.change(self.direct.control, command)
            except ERRORS as error:
                feedback = str(error)
        panel.send("bindings", config=panel.key_editor.document(), feedback=feedback)

    def request(self, panel, req):
        if req.get("op") == "popup-opened":
            panel.popup_open = True
            self.dismiss_others(panel)
            return
        if req.get("op") == "popup-closed":
            panel.popup_open = False
            # A new popup can follow in the next packet of the same dispatch.
            GLib.timeout_add(120, self.reconcile)
            return
        if self.locked or req.get("op") != "action":
            return
        action, value = req.get("action"), req.get("value", "")
        if action == "launch":
            self.launch(panel, value)
        elif action == "power":
            self.power(panel, value)
        elif action == "update":
            self.start_update(value)
            if value == "check":
                self.check_system_updates()
        elif action == "system-update" and value == "install":
            self.start_system_update(panel)
        elif action in ("desktop-add", "desktop-move", "desktop-remove"):
            self.change_desktop_item(panel, action, value)
        elif action in ("profile", "profile-all"):
            profile = json.loads(value) if isinstance(value, str) else value
            if not isinstance(profile, dict):
                raise ValueError("Expected a panel profile")
            panel.undo_profile = {k: self.profiles.data.get(k, {}) for k in ("panel_defaults", "panels")}
            self.profiles.set_panel(self.keys[panel.name], profile, action == "profile-all")
            self.reconcile()
        elif action == "profile-undo" and panel.undo_profile is not None:
            self.profiles.write(**panel.undo_profile)
            panel.undo_profile = None
            self.reconcile()
        elif action in ("pin", "unpin"):
            pins = self.profiles.pins()
            if action == "pin" and value not in pins and (value in self.apps or value in BUILTINS):
                pins.append(value)
            elif action == "unpin" and value in pins:
                pins.remove(value)
            self.profiles.write(pins=pins)
            self.reconcile()
        elif action == "save-layout":
            self.profiles.save_layout(list(self.outputs.values()), self.keys)
        elif action == "rotate":
            name = req.get("output") or panel.name
            if value not in ("normal", "90", "180", "270") or name not in self.outputs:
                raise ValueError("Invalid display rotation or disconnected display")
            output = self.outputs[name]
            self.direct.apply_display_profiles({name: {"transform": value}})
            try:
                self.profiles.save_rotation(output, self.keys[name], value)
            except ERRORS:
                self.direct.apply_display_profiles({name: {"transform": output["transform"]}})
                raise
        elif action == "bindings-get":
            self.bindings(panel)
        elif action == "bindings-edit":
            self.bindings(panel, json.loads(value))
        elif action == "open" and value in BUS_PANELS:
            self.open(panel, value)
        else:
            raise ValueError("Unknown panel action")

    def change_desktop_item(self, panel, action, value):
        item = json.loads(value)
        if not isinstance(item, dict) or not isinstance(item.get("id"), str):
            raise ValueError("Invalid desktop item")
        key = item["id"]
        kind, _, name = key.partition(":")
        items = self.desktop_items(panel)
        existing = next((entry for entry in items if entry["id"] == key), None)
        if action == "desktop-add":
            valid = ((kind == "app" and (name in self.apps or name in BUILTINS)) or
                     (kind == "widget" and (name in DESKTOP_WIDGETS or name in self.widget_definitions())))
            if not valid or existing or len(items) >= DESKTOP_ITEMS:
                return
        elif not existing:
            return
        if existing:
            items.remove(existing)
        if action != "desktop-remove":
            for coordinate in ("x", "y"):
                if type(item.get(coordinate)) is not int or not 0 <= item[coordinate] <= 10000:
                    raise ValueError("Invalid desktop position")
            items.append({field: item[field] for field in ("id", "x", "y")})
        raw = self.profiles.data.get("desktop_items")
        desktop = raw.copy() if isinstance(raw, dict) else {}
        desktop[self.keys[panel.name]] = items
        self.profiles.write(desktop_items=desktop)
        self.send_desktop_items(panel, self.widget_definitions())

    def close(self):
        self.live = False
        Gio.bus_unown_name(self.bus_owner)
        if self.bus_registration:
            connection, registration = self.bus_registration
            connection.unregister_object(registration)
        for source in self.retries.values():
            GLib.source_remove(source)
        for panel in self.panels.values():
            panel.stop()
        self.watch.force_exit()
        self.watch.wait(None)
        self.worker.shutdown(wait=False, cancel_futures=True)
        self.updater.shutdown(wait=False, cancel_futures=True)


def main():
    if os.environ.get("MAINLINE_SHELL_DESKTOP") != "1":
        sys.exit("Start desktop panels from a Mainline Shell desktop session")
    loop = GLib.MainLoop()
    desktop = Desktop(loop)
    GLib.unix_signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
    try:
        loop.run()
    finally:
        desktop.close()


if __name__ == "__main__":
    main()
