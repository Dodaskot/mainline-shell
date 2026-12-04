#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Persistent desktop panels and monitor-local launcher, dock and window overview."""

from concurrent.futures import ThreadPoolExecutor
from copy import deepcopy
from datetime import datetime
import json
import locale
from math import pi, tau
import os
from pathlib import Path
import signal
import socket
import stat
import subprocess
import sys
import time
from zlib import crc32

# Installed sessions share a directory with the service modules. Source tests
# run the entry point directly from shell/session.
source_dir = Path(__file__).resolve().parent
if not (source_dir / "desktop.py").exists():
    sys.path.insert(0, str(source_dir.parent))

from desktop_widgets import Gdk, Gtk, GtkLayerShell as Layer, Pango
from gi.repository import Gio, GLib
import cairo

from common import ShellError
from controls import Controls, UNAVAILABLE
from desktop import applications, search_text
from desktop_bindings import Importer, apply_config, profile_path
from desktop_native_bindings import NativeImporter, SKIPPED, apply_native, native_profile_path, shortcut_labels
from desktop_overview import OverviewPreview
from desktop_quick_details import DETAILS, STATUS_DETAILS, QuickDetails
import desktop_shortcuts as shortcuts
from desktop_state import (DEFAULT_PANEL, MODULES, OUTPUT_NAME, PANEL_NUMBERS, ZONES, DockGesture, Profiles,
                           Sway, WaylandDesktop, panel_profile, read_settings)
from desktop_state import mode_tuple, placement, windows_in
from desktop_update_view import UpdateView
from desktop_widgets import (GlyphMotion, app_icon, button, icon, label, layer, luminance, mark, palette,
                             replace_contents, style)


BUILTINS = {
    "files": ("Files", "Файли", "folder", "org.dodaskot.MainlineShell.Files"),
    "browser": ("Browser", "Браузер", "compass", "org.dodaskot.MainlineShell.Browser"),
    "terminal": ("Terminal", "Термінал", "terminal", "org.dodaskot.MainlineShell.Terminal"),
    "player": ("Player", "Плеєр", "play", "org.dodaskot.MainlineShell.Player"),
    "settings": ("Settings", "Налаштування", "sliders", "org.dodaskot.MainlineShell.Settings"),
}
NATIVE_APP_IDS = {details[3].casefold(): key for key, details in BUILTINS.items()}
NATIVE_APP_IDS["org.dodaskot.mainlineshell"] = "home"
DOCK_ITEM_WIDTHS = {"compact": 48, "regular": 64, "large": 72}
DOCK_ITEM_HEIGHT = 56
DOCK_GAP = 10  # logical pixels between the fixed dock and the output edge
TOP_GAP = 4  # logical pixels between the top panel and the output edges, as the approved desktop floats it
DOCK_SEARCH_LABEL_MIN_WIDTH = 720
DOCK_QUICK_ACTIONS = {"home": ("Home", "Дім", "home-grid"), "apps": ("Apps", "Програми", "stack")}
DOCK_TINTS = {"home": "sky", "apps": "lavender", "files": "mint", "browser": "aqua",
              "terminal": "lavender", "player": "rose", "settings": "lavender"}
APPLICATION_TINTS = {"files": "sky", "browser": "apricot", "terminal": "mint",
                     "player": "rose", "settings": "lavender", "panel-editor": "aqua"}
APPLICATION_TINT_ORDER = ("sky", "apricot", "mint", "lavender", "aqua", "rose")
APPLICATION_CARD_WIDTH, APPLICATION_CARD_HEIGHT = 192, 128
LAUNCHER_PAGE_DOTS_HEIGHT = 22  # the launcher's page indicator and its gap above (render 07)
LAUNCHER_PAGE_DOTS_MAX = 9  # more pages than this are numbered instead of dotted
APPLICATION_GRID_GAP = 12
MOD_NAMES = {
    "clock": ("Clock", "Годинник"), "workspaces": ("Workspaces", "Робочі столи"),
    "wifi": ("Wi-Fi", "Wi-Fi"), "bluetooth": ("Bluetooth", "Bluetooth"),
    "volume": ("Volume", "Гучність"), "battery": ("Battery", "Акумулятор"),
    "notifications": ("Notifications", "Сповіщення"), "panel": ("Quick settings", "Швидкі налаштування"),
    "power": ("Power", "Живлення"),
}
MODULE_GLYPHS = {"clock": "clock", "workspaces": "home-grid", "wifi": "wifi", "bluetooth": "bluetooth",
                 "volume": "speaker", "battery": "battery", "notifications": "notifications", "panel": "sliders",
                 "power": "power"}
MODULE_TINTS = {"clock": "apricot", "workspaces": "sky", "wifi": "mint", "bluetooth": "lavender", "volume": "aqua",
                "notifications": "rose", "battery": "mint", "panel": "lavender", "power": "rose"}
SIDE_NAMES = {"left": ("Left", "Ліворуч"), "center": ("Center", "Посередині"), "right": ("Right", "Праворуч")}
PANEL_KEYS = {
    "height": ("Top panel height", "Висота верхньої панелі"), "handle": ("Handle height", "Висота смуги"),
    "hold_ms": ("Hold (ms)", "Утримання (мс)"), "dock_mm": ("Dock threshold (mm)", "Поріг дока (мм)"),
    "overview_mm": ("Overview threshold (mm)", "Поріг огляду (мм)"),
    "px_per_mm": ("Pixels per mm (0 = auto)", "Пікселів на мм (0 = авто)"),
    "motion_ms": ("Motion duration (ms)", "Тривалість анімацій (мс)"),
}
DIGITS = (0, 0, 0, 1, 1, 2, 0)
TOP_POPUPS = ("quick", "notifications", "editor", "bindings", "power", "updates")
# These popups reuse a compositor glass shape of the same radius until the
# compositor names them itself. The role selects shape only.
UI_ERRORS = (ValueError, OSError, ShellError, GLib.Error, subprocess.SubprocessError)
# Native Settings and other session programs ask the desktop chrome to show one
# of its own panels on the focused display. The XDG session bus belongs to
# the same user; the method only opens chrome that a shortcut can open too.
BUS_NAME = "org.dodaskot.MainlineShell.Desktop"
BUS_PATH = "/org/dodaskot/MainlineShell/Desktop"
BUS_INTERFACE = Gio.DBusNodeInfo.new_for_xml("""
<node>
  <interface name="org.dodaskot.MainlineShell.Desktop1">
    <method name="Open"><arg name="panel" type="s" direction="in"/></method>
  </interface>
</node>""").interfaces[0]
# "audio" is Settings' Sound mixer: outputs and each application's volume in the chrome's own glass.
BUS_PANELS = ("editor", "bindings", "quick", "power", "launcher", "overview", "notifications", "updates", "audio")


def quoted(value):
    return '"' + str(value).replace("\\", "\\\\").replace('"', '\\"').replace("\n", " ") + '"'


def update_operation(operation, version):
    import desktop_update

    return desktop_update.install(expected_version=version) if operation == "install" else desktop_update.check()


def check_input(window, enabled, area=None):
    def apply(widget, *_):
        target = widget.get_window()
        if target is not None:
            region = cairo.Region()
            if widget.accept_input:
                content = widget.input_area if widget.input_area is not None else widget
                offset = content.translate_coordinates(widget, 0, 0)
                if offset is not None:
                    region.union(cairo.RectangleInt(*offset, content.get_allocated_width(), content.get_allocated_height()))
            target.input_shape_combine_region(region, 0, 0)

    if not hasattr(window, "accept_input"):
        window.connect("size-allocate", apply)
    window.accept_input = enabled
    window.input_area = area
    apply(window)


class Desktop:
    def __init__(self):
        if not Layer.is_supported():
            raise ValueError("Mainline Shell requires layer-shell for desktop panels")
        self.direct = WaylandDesktop() if os.environ.get("MAINLINE_SHELL_DIRECT") == "1" else None
        self.sway = None if self.direct else Sway()
        self.shortcuts = shortcut_labels(read_settings(native_profile_path()) if self.direct else {})
        self.profiles = Profiles()
        self.settings_path = self.profiles.path.with_name("settings.json")
        self.display = Gdk.Display.get_default()
        self.overview_preview = OverviewPreview.open() if self.direct else None
        self.monitor_geometry_handlers = {}
        self.bars = {}
        self.outputs = []
        self.workspaces = []
        self.fullscreen = set()
        self.windows = []
        self.window_sizes = {}
        self.applied = {}
        self.awaiting_modes = {}
        self.mode_retry = 0
        self.active_popup = None
        self.settings = {}
        self.wallpaper = None
        self.custom_wallpaper = None
        self.wallpaper_stamp = None
        self.css = None
        self.pending_refresh = 0
        self.controls = Controls()
        self.pool = ThreadPoolExecutor(max_workers=1, thread_name_prefix="mainline-controls")
        self.update_pool = ThreadPoolExecutor(max_workers=1, thread_name_prefix="mainline-update")
        self.update_state = {}
        self.update_busy = None
        self.update_error = ""
        self.control_future = None
        self.control_refresh_pending = False
        self.device = {}
        self.live = True
        self.apps = {}
        self.reload_apps()
        self.apps_monitor = Gio.AppInfoMonitor.get()
        self.apps_monitor.connect("changed", self.reload_apps)
        self.display.connect("monitor-added", self.monitor_added)
        self.display.connect("monitor-removed", self.monitor_removed)
        if self.direct:
            for index in range(self.display.get_n_monitors()):
                self.watch_monitor_geometry(self.display.get_monitor(index))
        events = '["workspace","output","window","tick"]'
        monitor = [str(self.direct.control), "watch"] if self.direct else ["swaymsg", "-s", self.sway.ipc, "-m", "-r", "-t", "subscribe", events]
        self.subscriber = Gio.Subprocess.new(monitor, Gio.SubprocessFlags.STDOUT_PIPE)
        self.events = Gio.DataInputStream.new(self.subscriber.get_stdout_pipe())
        self.events.read_line_async(GLib.PRIORITY_DEFAULT, None, self.event)
        self.bus_registration = None
        self.bus_owner = Gio.bus_own_name(Gio.BusType.SESSION, BUS_NAME, Gio.BusNameOwnerFlags.NONE,
                                          self.bus_acquired, None, None)
        self.tick()
        self.refresh()
        self.refresh_controls()
        GLib.timeout_add_seconds(1, self.tick)
        GLib.timeout_add_seconds(4, self.refresh_controls)

    def bus_acquired(self, connection, _name):
        try:
            self.bus_registration = (connection, connection.register_object(BUS_PATH, BUS_INTERFACE, self.bus_call))
        except GLib.Error as error:
            print(f"mainline-shell: desktop bus: {error}", file=sys.stderr)

    def bus_call(self, _connection, _sender, _path, _interface, method, parameters, invocation):
        panel, = parameters.unpack()
        if method != "Open" or panel not in BUS_PANELS:
            invocation.return_dbus_error("org.freedesktop.DBus.Error.InvalidArgs", "Unknown desktop panel")
            return
        bar = self.bars.get(self.focused_output())
        if bar is None:
            invocation.return_dbus_error("org.freedesktop.DBus.Error.Failed", "No desktop output")
            return
        GLib.idle_add(lambda: bar.open(panel, standalone=panel in DETAILS) and False)
        invocation.return_value(None)

    def tr(self, english, ukrainian, german=None):
        chosen = self.settings.get("language")
        if chosen is None:
            code = (os.environ.get("LANGUAGE") or locale.getlocale()[0] or "").split(":")[0]
            chosen = {"uk": 1, "de": 2}.get(code[:2], 0)
        if chosen == 2 and german is not None:
            return german
        return ukrainian if chosen == 1 else english

    def reload_apps(self, *_):
        self.apps_error = False
        try:
            self.apps = applications()
        except UI_ERRORS as error:
            self.apps_error = True
            print(f"mainline-shell: application catalog: {error}", file=sys.stderr)
        if self.active_popup and self.active_popup.refresh_launcher:
            self.active_popup.refresh_launcher(force=True)

    def refresh_wallpaper(self):
        path = self.settings_path.with_name("wallpaper.png")
        try:
            state = path.lstat()
            stamp = (state.st_dev, state.st_ino, state.st_mtime_ns, state.st_size)
        except OSError:
            stamp = None
        if stamp == self.wallpaper_stamp:
            return
        self.wallpaper_stamp = stamp
        self.custom_wallpaper = None
        if stamp is not None and stat.S_ISREG(state.st_mode) and state.st_uid == os.getuid():
            try:
                flags = os.O_RDONLY | os.O_CLOEXEC | os.O_NOFOLLOW | os.O_NONBLOCK
                with os.fdopen(os.open(path, flags), "rb") as source:
                    opened = os.fstat(source.fileno())
                    if not stat.S_ISREG(opened.st_mode) or opened.st_uid != os.getuid() or opened.st_size > 20 * 1024**2:
                        raise ValueError("Invalid wallpaper file")
                    header = source.read(24)
                    if (len(header) != 24 or header[:16] != b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR" or
                            any(not 0 < int.from_bytes(header[i:i+4], "big") <= 2560 for i in (16, 20))):
                        raise ValueError("Invalid wallpaper dimensions")
                    source.seek(0)
                    self.custom_wallpaper = cairo.ImageSurface.create_from_png(source)
            except (OSError, ValueError, cairo.Error):
                pass
        for bar in self.bars.values():
            bar.wall.queue_draw()

    def tick(self):
        self.refresh_wallpaper()
        new = read_settings(self.settings_path)
        if self.css is None or self.settings != new:
            if self.css is not None:
                Gtk.StyleContext.remove_provider_for_screen(Gdk.Screen.get_default(), self.css)
            self.settings = new
            code = self.settings.get("theme")
            path = Path(os.environ.get("MAINLINE_SHELL_LIBDIR", source_dir)) / f"wallpaper-{code}.png"
            self.wallpaper = (cairo.ImageSurface.create_from_png(str(path))
                              if code in ("daylight", "aurora") and path.is_file() else None)
            self.css = style(self.settings)
            Gtk.StyleContext.add_provider_for_screen(Gdk.Screen.get_default(), self.css, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
            if self.direct:
                try:
                    self.direct.command("reload-decoration-theme")
                except UI_ERRORS as error:
                    print(f"mainline-shell: desktop decoration theme: {error}", file=sys.stderr)
            for bar in self.bars.values():
                bar.rebuild_top()
                bar.wall.queue_draw()
                bar.update_dock_shadow()
                if bar.fixed_dock:
                    bar.resize_bottom()
                elif bar.dock_canvas:
                    bar.size_dock()
                    bar.dock_canvas.queue_draw()
        for bar in self.bars.values():
            bar.update_clock()
        return GLib.SOURCE_CONTINUE

    def duration(self, bar):
        return (bar.profile["motion_ms"] if self.settings.get("animation") not in (5, "off")
                and Gtk.Settings.get_default().get_property("gtk-enable-animations") else 0)

    def refresh_controls(self):
        if self.control_future is None:
            self.control_future = self.pool.submit(self.controls.snapshot)
            self.control_future.add_done_callback(lambda future: GLib.idle_add(self.control_result, future))
        return GLib.SOURCE_CONTINUE

    def control_result(self, future):
        self.control_future = None
        if not self.live:
            return GLib.SOURCE_REMOVE
        try:
            self.device = future.result()
        except UNAVAILABLE as error:
            print(f"mainline-shell: desktop controls: {error}", file=sys.stderr)
        for bar in self.bars.values():
            bar.update_status()
            if bar.details:
                bar.details.refresh(self.device)
            elif bar.popup_kind == "quick":
                bar.refresh_quick()
            elif bar.popup_kind == "power":
                bar.refresh_power()
        if self.control_refresh_pending:
            self.control_refresh_pending = False
            self.refresh_controls()
        return GLib.SOURCE_REMOVE

    def change_control(self, words, failed, finished=None):
        future = self.pool.submit(self.controls.change, words)

        def finish():
            if not self.live:
                return GLib.SOURCE_REMOVE
            try:
                future.result()
            except UNAVAILABLE:
                failed(self.tr("This control is unavailable or changed", "Ця дія зараз недоступна або стан змінився"))
            finally:
                if finished:
                    finished()
            if self.control_future is None:
                self.refresh_controls()
            else:
                self.control_refresh_pending = True
            return GLib.SOURCE_REMOVE

        future.add_done_callback(lambda _: GLib.idle_add(finish))

    def refresh_update_view(self):
        if self.active_popup and self.active_popup.update_view:
            self.active_popup.update_view.refresh(self.update_state, self.update_busy, self.update_error)
        elif self.active_popup and self.active_popup.popup_kind == "quick" and not self.active_popup.popup_closing:
            self.active_popup.render_controls()

    def start_update(self, operation="check"):
        if self.update_busy or (operation == "install" and self.update_state.get("state") != "available"):
            self.refresh_update_view()
            return
        self.update_busy = operation
        self.update_error = ""
        self.refresh_update_view()

        def finish(future):
            if not self.live:
                return GLib.SOURCE_REMOVE
            self.update_busy = None
            try:
                self.update_state = future.result()
            except Exception as error:
                self.update_state = {}
                self.update_error = str(error) or type(error).__name__
            self.refresh_update_view()
            return GLib.SOURCE_REMOVE

        future = self.update_pool.submit(update_operation, operation, self.update_state.get("latest", ""))
        future.add_done_callback(lambda completed: GLib.idle_add(finish, completed))

    def event(self, stream, result):
        try:
            line, size = stream.read_line_finish_utf8(result)
            if not size:
                Gtk.main_quit()
                return
            event = json.loads(line)
            action = event.get("payload", "")
            if self.direct and event.get("action"):
                bar = self.bars.get(event["output"])
                if bar:
                    if event["action"] == "window-menu":
                        _, _, windows, _ = self.direct.snapshot()
                        window = next((w for w in windows if w.id == event["id"] and w.output == bar.name
                                       and w.workspace_active and not w.hidden), None)
                        if window:
                            bar.open("window-menu", toggle=True, menu=(window, event["x"], event["y"]))
                    else:
                        self.open_shortcut(bar, event["action"])
            elif action.startswith("mainline-desktop-window-"):
                self.caption_event(action.removeprefix("mainline-desktop-window-"))
            elif action.startswith("mainline-desktop-"):
                popup = action.removeprefix("mainline-desktop-")
                bar = self.bars.get(self.focused_output())
                if bar:
                    self.open_shortcut(bar, popup)
            elif event.get("change") == "focus" and self.active_popup:
                output = self.focused_output()
                if self.active_popup.name != output or event.get("container"):
                    self.active_popup.dismiss()
            self.queue_refresh()
        except UI_ERRORS as error:
            print(f"mainline-shell: desktop IPC: {error}", file=sys.stderr)
        stream.read_line_async(GLib.PRIORITY_DEFAULT, None, self.event)

    def open_shortcut(self, bar, action):
        if action == "dismiss-popup":
            bar.dismiss()
        elif action == "terminal":
            self.launch(bar, "terminal")
        elif action == "settings":
            bar.open("editor")
        elif action in ("bindings", "audio"):
            bar.open(action, standalone=action == "audio")
        elif action == "dock" and bar.fixed_dock:
            if bar.fullscreen:
                bar.open("launcher", toggle=True)
            else:
                bar.toggle_keyboard_dock()
        elif action in ("dock", "overview", "launcher", "quick"):
            bar.open(action, toggle=True)

    def queue_refresh(self, *_):
        if not self.pending_refresh:
            self.pending_refresh = GLib.timeout_add(45, self.refresh)

    def watch_monitor_geometry(self, monitor):
        if monitor not in self.monitor_geometry_handlers:
            # GDK may publish the final origin after the compositor's output
            # event. Matching bars by origin must run again when it arrives.
            self.monitor_geometry_handlers[monitor] = monitor.connect("notify::geometry", self.queue_refresh)

    def monitor_added(self, _display, monitor):
        if self.direct:
            self.watch_monitor_geometry(monitor)
        self.queue_refresh()

    def monitor_removed(self, _display, monitor):
        handler = self.monitor_geometry_handlers.pop(monitor, None)
        if handler is not None:
            monitor.disconnect(handler)
        for name, bar in self.bars.items():
            if bar.monitor == monitor:
                self.applied.pop(name, None)
        self.queue_refresh()

    def focused_output(self):
        if self.direct:
            return next((output["name"] for output in self.outputs if output.get("focused")), next(iter(self.bars), ""))
        workspaces = self.sway.request("get_workspaces")
        fallback = next(iter(self.bars), "")
        return next((entry["output"] for entry in workspaces if entry.get("focused")), fallback)

    def retry_display_modes(self):
        try:
            outputs = [output for output in self.direct.snapshot()[0] if output["active"]]
            if self.direct.display_changes_deferred:
                # The unlock event re-arms pending modes, using fresh output state.
                self.mode_retry = 0
                return GLib.SOURCE_REMOVE
            keys = self.profiles.keys(outputs)
            requested = {}
            for output in outputs:
                name = output["name"]
                if saved := self.awaiting_modes.get(name):
                    identity, fallback, mode = saved
                    if (keys.get(name) == identity and mode_tuple(output.get("current_mode")) == fallback
                            and self.profiles.display_changes(output, identity).get("mode") == mode):
                        requested[name] = {"mode": mode}
            waiting = self.direct.apply_display_profiles(requested)
            self.awaiting_modes = {name: saved for name, saved in self.awaiting_modes.items() if name in waiting}
        except UI_ERRORS:
            return GLib.SOURCE_CONTINUE
        if self.awaiting_modes:
            return GLib.SOURCE_CONTINUE
        self.mode_retry = 0
        return GLib.SOURCE_REMOVE

    def refresh(self):
        self.pending_refresh = 0
        try:
            if self.direct:
                self.outputs, self.workspaces, self.windows, self.fullscreen = self.direct.snapshot()
            else:
                self.outputs = self.sway.request("get_outputs")
                self.workspaces = self.sway.request("get_workspaces")
                self.windows, self.fullscreen = windows_in(self.sway.request("get_tree"), self.windows)
            live_pids = {window.pid for window in self.windows}
            self.window_sizes = {pid: saved for pid, saved in self.window_sizes.items() if pid in live_pids}
            keys = self.profiles.keys(self.outputs)
        except UI_ERRORS as error:
            print(f"mainline-shell: desktop refresh: {error}", file=sys.stderr)
            return GLib.SOURCE_REMOVE
        outputs = {item["name"]: item for item in self.outputs if item.get("active") and not item.get("non_desktop")}
        pending = {name: keys[name] for name in outputs if self.applied.get(name) != keys[name]}
        self.applied = {key: value for key, value in self.applied.items() if key in outputs}
        if not self.direct:
            self.applied.update(pending)
            for name, identity in pending.items():
                if change := self.profiles.display_command(outputs[name], identity):
                    self.action(change)
        elif self.direct.display_changes_deferred:
            if self.active_popup and self.active_popup.popup_kind == "overview":
                self.active_popup.dismiss(immediate=True)
            if self.mode_retry:
                GLib.source_remove(self.mode_retry)
                self.mode_retry = 0
        else:
            try:
                changes = {name: fields for name, identity in pending.items()
                           if (fields := self.profiles.display_changes(outputs[name], identity))}
                waiting = self.direct.apply_display_profiles(changes)
                # Keep failed transactions pending for the next desktop event.
                self.applied.update(pending)
                for name in pending.keys() - waiting:
                    self.awaiting_modes.pop(name, None)
                for name in waiting:
                    self.awaiting_modes[name] = (keys[name], mode_tuple(outputs[name].get("current_mode")),
                                                 changes[name]["mode"])
                if self.awaiting_modes and not self.mode_retry:
                    self.mode_retry = GLib.timeout_add_seconds(2, self.retry_display_modes)
            except UI_ERRORS as error:
                print(f"mainline-shell: could not restore display layout: {error}", file=sys.stderr)
        monitors = [self.display.get_monitor(i) for i in range(self.display.get_n_monitors())]
        matches = {}
        for name, output in outputs.items():
            rect = output["rect"]
            # Use coordinates from the compositor's logical layout, not the
            # connector index or integer buffer scale used by GTK3.
            same_origin = [monitor for monitor in monitors
                           if (monitor.get_geometry().x, monitor.get_geometry().y) == (rect["x"], rect["y"])]
            if same_origin:
                monitor = min(same_origin, key=lambda m: abs(m.get_geometry().width - rect["width"])
                              + abs(m.get_geometry().height - rect["height"]))
                monitors.remove(monitor)
                matches[name] = monitor
        for name in set(self.bars) - set(matches):
            self.bars.pop(name).destroy()
        for name, monitor in matches.items():
            output = outputs[name]
            identity = keys[name]
            bar = self.bars.get(name)
            if bar is None or bar.monitor != monitor or bar.identity != identity:
                if bar:
                    bar.destroy()
                self.bars[name] = bar = Output(self, monitor, output, identity)
            bar.refresh(output, name in self.fullscreen or "*" in self.fullscreen)
        return GLib.SOURCE_REMOVE

    def action(self, command):
        try:
            self.sway.command(command)
            return True
        except UI_ERRORS as error:
            print(f"mainline-shell: {error}", file=sys.stderr)
            return False

    def workspace_action(self, output, number, window=None):
        try:
            if window is None:
                self.direct.select_workspace(output, number)
            else:
                self.direct.move_workspace(window, number)
        except UI_ERRORS as error:
            print(f"mainline-shell: workspace action: {error}", file=sys.stderr)

    def launch(self, bar, key):
        if bar:
            if self.direct:
                self.direct.focus(bar.name)
            else:
                self.action(f"focus output {bar.name}")
        if key in BUILTINS or key == "home":
            arguments = ["mainline-shell", "--desktop-page", key]
            if key == "terminal":
                arguments = [sys.executable, "-B", str(Path(__file__).with_name("desktop_terminal.py"))]
            subprocess.Popen(arguments, stdin=subprocess.DEVNULL, start_new_session=True)
        elif key in self.apps:
            if not self.apps[key].launch([], None):
                raise OSError("Could not launch the desktop application")
        if bar:
            bar.dismiss()

    def app_key(self, window):
        identifier = (window.app or "").casefold()
        if identifier in NATIVE_APP_IDS:
            return NATIVE_APP_IDS[identifier]
        return next((key for key in self.apps if key.removesuffix(".desktop").casefold() == identifier),
                    "window:" + identifier)

    def app_details(self, key, window=None):
        if key in BUILTINS:
            en, uk, symbol, _ = BUILTINS[key]
            return self.tr(en, uk), symbol, None
        app = self.apps.get(key)
        name = app.get_display_name() if app else (window.app or window.title if window else key)
        return name, "application-x-executable-symbolic", app

    def change_window(self, window, change, output=None):
        if self.direct:
            try:
                self.direct.window(window, change, output)
            except UI_ERRORS as error:
                print(f"mainline-shell: desktop action: {error}", file=sys.stderr)
                return False
            return True
        prefix = f"[con_id={window.id}]"
        if change == "focus":
            command = "scratchpad show" if window.hidden else "focus"
        elif change == "move" and output in self.bars and OUTPUT_NAME.fullmatch(output):
            command = f"move container to output {output}"
        elif change == "minimize":
            command = "move scratchpad"
        elif change == "close":
            command = "kill"
        else:
            return
        if self.action(f"{prefix} {command}"):
            self.queue_refresh()

    def caption_event(self, message):
        operation, _, process = message.partition(":")
        if operation not in ("minimize", "maximize") or not process.isdecimal():
            return
        pid = int(process)
        live, _ = windows_in(self.sway.request("get_tree"), self.windows)
        if not any(w.pid == pid and w.app.casefold() in NATIVE_APP_IDS and NATIVE_APP_IDS[w.app.casefold()] != "terminal"
                   for w in live):
            return
        descriptor = os.pidfd_open(pid)
        try:
            saved = placement(self.sway, pid, operation, self.window_sizes.get(pid))
            self.window_sizes[pid] = saved
            if operation == "maximize":
                signal.pidfd_send_signal(descriptor, signal.SIGRTMIN + 3)
        finally:
            os.close(descriptor)

    def close(self):
        self.live = False
        for monitor, handler in self.monitor_geometry_handlers.items():
            monitor.disconnect(handler)
        self.monitor_geometry_handlers.clear()
        for screen in list(self.bars.values()):
            screen.destroy()
        if self.overview_preview:
            self.overview_preview.close()
        if self.bus_registration:
            connection, registration = self.bus_registration
            connection.unregister_object(registration)
        Gio.bus_unown_name(self.bus_owner)
        self.subscriber.force_exit()
        self.subscriber.wait(None)
        self.pool.shutdown(wait=False, cancel_futures=True)
        self.update_pool.shutdown(wait=False, cancel_futures=True)


class Output:
    def __init__(self, desktop, monitor, output, identity):
        self.desktop = desktop
        self.tr = desktop.tr
        self.monitor = monitor
        self.name = output["name"]
        self.identity = identity
        self.profile = desktop.profiles.panel(identity)
        self.output = output
        self.fullscreen = None
        self.popup = None
        self.popup_menu_target = None
        self.popup_anchor = None
        self.popup_back = False
        self.details = None
        self.update_view = None
        self.popup_kind = ""
        self.launcher_grid = None
        self.refresh_launcher = None
        self.popup_preview = False
        self.popup_closing = False
        self.popup_motion = 0
        self.preview_wells = {}
        self.preview_idle = 0
        self.popup_key = ()
        self.notice_peer = None
        self.notice_watch = 0
        self.notice_view = ()
        self.quick_scroller = None
        self.active_workspace = None
        self.dock_cue_update = 0
        self.gesture = None
        self.contacts = set()
        self.gesture_source = 0
        self.dock_canvas = None
        self.dock_progress = 0.0
        self.dock_target = 0.0
        self.dock_motion = 0
        self.dock_closing = False
        self.fixed_dock = False
        self.dock_keyboard = False
        self.fixed_dock_key = ()
        self.bottom_size = None
        self.dock_shadow = None
        self.wall = layer("mainline-wallpaper", monitor, Layer.Layer.BACKGROUND, ("TOP", "RIGHT", "BOTTOM", "LEFT"), -1)
        self.wall.connect("draw", self.draw_wallpaper)
        self.wall.add_events(Gdk.EventMask.BUTTON_PRESS_MASK)
        self.wall.connect("button-press-event", self.wallpaper_pressed)
        self.wall.show()
        # The wallpaper takes pointer input only for its context panel. As a
        # background layer without keyboard interactivity it never takes focus.
        check_input(self.wall, True)
        self.top = layer("mainline-topbar", monitor, Layer.Layer.TOP, ("TOP", "LEFT", "RIGHT"), self.profile["height"])
        self.top.add_events(Gdk.EventMask.BUTTON_PRESS_MASK)
        self.top.connect("button-press-event", self.top_menu)
        self.row = mark(Gtk.Box(spacing=8), "ml-top", "ml-chrome-glass")
        # The panel floats TOP_GAP clear of the output's edges (render 00); the top gap counts in what it
        # reserves (top_reserve), as the dock's gap does below.
        for side in (Layer.Edge.TOP, Layer.Edge.LEFT, Layer.Edge.RIGHT):
            Layer.set_margin(self.top, side, TOP_GAP)
        self.top.add(self.row)
        self.handle = layer("mainline-handle", monitor, Layer.Layer.TOP, ("BOTTOM",), self.profile["handle"])
        self.edge = mark(Gtk.Button(can_focus=False), "ml-handle")
        self.grip = mark(Gtk.Box(halign=Gtk.Align.CENTER, valign=Gtk.Align.CENTER), "ml-grip")
        self.grip.set_size_request(65, 4)
        self.edge.add(self.grip)
        self.edge.add_events(Gdk.EventMask.TOUCH_MASK)
        self.edge.connect("clicked", lambda _: self.open("dock", toggle=True))
        self.edge.connect("touch-event", self.touch)
        self.handle.connect("unmap", lambda _: self.cancel_gesture(immediate=True))
        self.handle.connect("notify::has-toplevel-focus", self.dock_focus_changed)
        self.handle.connect("key-press-event", self.dock_key_pressed)
        self.handle.add(self.edge)
        self.rebuild_top()
        self.resize()

    def draw_wallpaper(self, widget, cr):
        image = self.desktop.custom_wallpaper or self.desktop.wallpaper
        if image is None:
            color = Gdk.RGBA()
            color.parse(palette(self.desktop.settings)[-1])
            cr.set_source_rgb(color.red, color.green, color.blue)
        else:
            width, height = widget.get_allocated_width(), widget.get_allocated_height()
            scale = max(width / image.get_width(), height / image.get_height())
            cr.translate((width - scale * image.get_width()) / 2, (height - scale * image.get_height()) / 2)
            cr.scale(scale, scale)
            cr.set_source_surface(image)
        cr.paint()
        return False

    def wallpaper_pressed(self, _widget, event):
        if event.button == 3 and event.type == Gdk.EventType.BUTTON_PRESS:
            self.open("desktop-menu", anchor=(int(event.x), int(event.y), "point", "desktop"))
            return True
        return False

    def top_reserve(self):
        """What the top panel keeps clear of windows and popups: its height and its gap to the edge."""
        return self.profile["height"] + TOP_GAP

    def resize(self):
        height = self.profile["height"]
        Layer.set_exclusive_zone(self.top, height)
        self.top.set_size_request(-1, height)
        self.top.resize(1, height)
        self.configure_bottom()
        self.resize_bottom()
        if self.popup:
            self.position_popup()
        self.set_dock_tooltip()
        self.edge.get_accessible().set_name(self.tr("Open dock", "Відкрити док"))

    def configure_bottom(self):
        fixed = self.profile["dock_mode"] == "always"
        if self.fixed_dock == fixed:
            return
        if self.popup_kind == "dock":
            self.dismiss(immediate=True)
        self.release_keyboard_dock()
        self.cancel_gesture(immediate=True)
        self.handle.remove(self.handle.get_child())
        self.fixed_dock = fixed
        if fixed:
            body = mark(Gtk.Box(orientation=Gtk.Orientation.VERTICAL), "ml-glass", "ml-chrome-glass", "ml-dock")
            self.handle.add(body)
            self.build_dock(body)
        else:
            self.handle.add(self.edge)
        self.handle.get_child().show_all()
        Layer.set_keyboard_mode(self.handle, Layer.KeyboardMode.ON_DEMAND if fixed else Layer.KeyboardMode.NONE)

    def resize_bottom(self):
        # The fixed dock floats over the output's bottom edge like the approved desktop; the gap
        # counts in what it reserves (bottom_size), so windows and popups keep clear of it.
        gap = 0
        if self.fixed_dock:
            width = self.dock_width()
            height = max(68, self.handle.get_child().get_preferred_height()[1])
            gap = DOCK_GAP
        else:
            width, height = 144, self.profile["handle"]
        self.update_dock_shadow(width)
        if self.bottom_size == (width, height + gap):
            return
        self.bottom_size = width, height + gap
        Layer.set_margin(self.handle, Layer.Edge.BOTTOM, gap)
        Layer.set_exclusive_zone(self.handle, height)
        self.handle.set_size_request(width, height)
        self.handle.resize(width, height)

    def update_dock_shadow(self, width=None):
        """A soft shadow cast upwards by the fixed dock onto windows that pass under it.

        It is a separate, input-transparent layer just above the dock's
        reservation, so the dock's glass keeps the exact dock shape.
        """
        wanted = self.fixed_dock and self.desktop.settings.get("effects") != 0 and not (
            self.fullscreen and not self.desktop.direct)
        if not wanted:
            if self.dock_shadow:
                self.dock_shadow.destroy()
                self.dock_shadow = None
            return
        if self.dock_shadow is None:
            self.dock_shadow = layer("mainline-dock-shadow", self.monitor, Layer.Layer.TOP, ("BOTTOM",), 0)
            self.dock_shadow.set_app_paintable(True)
            self.dock_shadow.connect("draw", self.draw_dock_shadow)
            self.dock_shadow.show()
            check_input(self.dock_shadow, False)
        width = (width or self.dock_target_width or 400) + 36
        if self.dock_shadow.get_size() != (width, 14):
            self.dock_shadow.set_size_request(width, 14)
            self.dock_shadow.resize(width, 14)
        self.dock_shadow.queue_draw()

    def draw_dock_shadow(self, widget, cr):
        width, height = widget.get_allocated_width(), widget.get_allocated_height()
        light = luminance(palette(self.desktop.settings)[0]) < .35
        red, green, blue = (.17, .21, .40) if light else (0, 0, 0)
        vertical = cairo.LinearGradient(0, 0, 0, height)
        vertical.add_color_stop_rgba(0, red, green, blue, 0)
        vertical.add_color_stop_rgba(.5, red, green, blue, .06 if light else .14)
        vertical.add_color_stop_rgba(1, red, green, blue, .22 if light else .42)
        ends = cairo.LinearGradient(0, 0, width, 0)
        fade = min(.2, 40 / max(1, width))
        for offset, alpha in ((0, 0), (fade, 1), (1 - fade, 1), (1, 0)):
            ends.add_color_stop_rgba(offset, 0, 0, 0, alpha)
        cr.set_operator(cairo.OPERATOR_SOURCE)
        cr.set_source_rgba(0, 0, 0, 0)
        cr.paint()
        cr.set_operator(cairo.OPERATOR_OVER)
        cr.push_group()
        cr.set_source(vertical)
        cr.paint()
        cr.pop_group_to_source()
        cr.mask(ends)
        return True

    def refresh(self, output, fullscreen):
        resized = output["rect"] != self.output["rect"]
        self.output = output
        if resized and (self.details or self.update_view or self.popup_menu_target or self.popup_anchor
                        or self.launcher_grid or self.dock_canvas):
            self.position_popup()
        if resized and self.popup_kind == "overview":
            self.size_overview()
        if self.desktop.direct:
            current = next((ws["num"] for ws in self.desktop.workspaces
                            if ws["output"] == self.name and ws["visible"]), None)
            if current is not None and self.active_workspace is not None and current != self.active_workspace:
                self.cancel_gesture(immediate=True)
                self.dismiss(immediate=True)
            self.active_workspace = current
        self.update_workspaces()
        if self.fixed_dock:
            if self.fixed_dock_snapshot() != self.fixed_dock_key:
                self.fill_dock()
            self.resize_bottom()
        key = self.window_key()
        if (self.popup_kind in ("dock", "overview") and not self.popup_preview
                and not self.popup_closing and key != self.popup_key):
            self.update_popup_windows()
        if self.popup_menu_target and not self.popup_closing:
            target = self.popup_menu_target[0]
            if not any(w.id == target.id and w.output == self.name and w.workspace_active and not w.hidden
                       and w.maximized == target.maximized and w.fullscreen == target.fullscreen for w in key):
                self.dismiss(immediate=True)
        if fullscreen != self.fullscreen:
            initial = self.fullscreen is None
            self.fullscreen = fullscreen
            if fullscreen:
                self.cancel_gesture(immediate=True)
                self.dismiss(immediate=True)
                if not self.desktop.direct:
                    self.top.hide()
                    self.handle.hide()
            self.update_dock_shadow()
            # The native compositor suppresses these mapped TOP layers on
            # fullscreen outputs without giving up their exclusive zones.
            if (self.desktop.direct and initial) or (not self.desktop.direct and not fullscreen):
                self.top.show_all()
                self.handle.show_all()
            self.update_status()
        if self.popup_kind == "editor" and not self.popup_closing:
            self.refresh_rotation_displays()

    def set_profile(self, profile):
        density = self.profile["density"]
        self.profile = panel_profile(profile)
        if self.profile["density"] != density and (self.fixed_dock or self.popup_kind == "dock"):
            self.resize_dock_items()
        self.resize()
        self.rebuild_top()

    def rebuild_top(self):
        replace_contents(self.row)
        self.clock = None
        self.workspaces = None
        self.status = {}
        for zone in ZONES:
            items = Gtk.Box(spacing=5)
            if zone == "center":
                self.row.set_center_widget(items)
            elif zone == "left":
                self.row.pack_start(items, False, False, 0)
            else:
                self.row.pack_end(items, False, False, 0)
            for name in self.profile[zone]:
                if name == "clock":
                    parts = Gtk.Box(spacing=8)
                    parts.add(mark(icon("stack"), "ml-accent"))
                    self.clock = mark(label(), "ml-clock")
                    parts.add(self.clock)
                    items.add(parts)
                elif name == "workspaces":
                    self.workspaces = mark(Gtk.Box(spacing=5), "ml-workspaces")
                    items.add(self.workspaces)
                else:
                    self.status[name] = Gtk.Box()
                    items.add(self.status[name])
        for item in ("compact", "regular", "large"):
            context = self.row.get_style_context()
            (context.add_class if item == self.profile["density"] else context.remove_class)("ml-" + item)
        self.row.show_all()
        self.update_clock()
        self.update_workspaces(force=True)
        self.update_status()

    def top_menu(self, _widget, event):
        if event.button != 3:
            return False
        menu = Gtk.Menu()
        for title, action in ((self.tr("Configure panel", "Налаштувати панель"), lambda: self.open("editor")),
                              (self.tr("Keyboard shortcuts", "Клавіатурні скорочення"), lambda: self.open("bindings"))):
            item = Gtk.MenuItem(label=title)
            item.connect("activate", lambda _, use=action: use())
            menu.append(item)
        entries = [ws for ws in self.desktop.workspaces if ws["output"] == self.name] if self.desktop.direct else []
        if entries:
            # The workspace numbers in the panel show the first three. Every
            # workspace of this display stays reachable from here.
            menu.append(Gtk.SeparatorMenuItem())
            branch = Gtk.MenuItem(label=self.tr("All workspaces", "Усі робочі столи"))
            targets = Gtk.Menu()
            for entry in entries:
                item = Gtk.MenuItem(label=self.workspace_label(entry["num"], entry["windows"], entry["visible"]))
                item.connect("activate", lambda _, target=entry["num"]: self.desktop.workspace_action(self.name, target))
                targets.append(item)
            branch.set_submenu(targets)
            menu.append(branch)
        menu.show_all()
        menu.popup_at_pointer(event)
        return True

    def update_clock(self):
        if self.clock is None:
            return
        fmt = self.profile["time"]
        now = datetime.now()
        clock = now.strftime("%-I:%M %p" if fmt.startswith("12") else "%H:%M")
        if fmt.endswith("date"):
            clock += " · " + now.strftime("%a, %-d %b")
        if self.clock.get_text() != clock:
            self.clock.set_text(clock)

    def update_workspaces(self, *, force=False):
        if self.workspaces is None:
            return
        entries = [ws for ws in self.desktop.workspaces if ws["output"] == self.name]
        relevant = [(ws["name"], ws.get("num", -1), ws.get("visible", False), ws.get("windows", 0))
                    for ws in entries]
        if not force and getattr(self, "workspace_key", None) == relevant:
            return
        self.workspace_key = relevant
        replace_contents(self.workspaces)
        if self.desktop.direct:
            # Keep the active workspace visible while keeping the panel usable on portrait outputs.
            relevant = [row for row in relevant if row[1] <= 3 or row[2]]
        for name, number, active, count in relevant:
            caption = str(number) if number >= 0 else name
            if self.desktop.direct:
                item = button(caption, lambda target=number: self.desktop.workspace_action(self.name, target), focus=False)
                hint = self.workspace_label(number, count, active)
            else:
                item = button(caption, lambda target=name: self.desktop.action(f"workspace {quoted(target)}"), focus=False)
                hint = name
            item.set_tooltip_text(hint)
            item.get_accessible().set_name(hint)
            if active:
                mark(item, "ml-active")
            self.workspaces.add(item)
        self.workspaces.show_all()

    def workspace_label(self, number, count, active=False):
        name = self.tr(f"Workspace {number}", f"Робочий стіл {number}")
        details = self.tr(f"Windows {count}", f"Вікон {count}")
        if active:
            details += self.tr(" · Active", " · Активний")
        return f"{name} · {details}"

    def workspace_picker(self, entries, title, window=None):
        picker = mark(Gtk.MenuButton(), "ml-button")
        picker.add(icon("workspaces"))
        picker.set_tooltip_text(title)
        picker.get_accessible().set_name(title)
        targets = Gtk.Menu()
        for entry in entries:
            number = entry["num"]
            text = self.workspace_label(number, entry["windows"], entry["visible"])
            item = Gtk.MenuItem(label=text)
            item.connect("activate", lambda _, target=number: self.desktop.workspace_action(self.name, target, window))
            targets.append(item)
        targets.show_all()
        picker.set_popup(targets)
        return picker

    def update_status(self):
        data = self.desktop.device
        wifi = data.get("wifi")
        bt = data.get("bluetooth")
        volume = data.get("sound")
        battery = data.get("battery")
        icons = {"panel": ("sliders", ""), "notifications": ("notifications", ""), "power": ("power", "")}
        if wifi:
            strength = wifi.get("strength") or 0
            levels = ("none", "weak", "ok", "good", "excellent")
            signal_name = f"network-wireless-signal-{levels[min(4, strength // 20)]}-symbolic"
            icons["wifi"] = (signal_name if wifi["enabled"] else "network-wireless-offline-symbolic", wifi.get("ssid", ""))
        if bt:
            icons["bluetooth"] = ("bluetooth-active-symbolic" if bt["powered"] else "bluetooth-disabled-symbolic",
                                  ", ".join(item["name"] for item in bt["devices"]))
        if volume:
            icons["volume"] = ("audio-volume-muted-symbolic" if volume["muted"] else "audio-volume-high-symbolic", f'{volume["percent"]}%')
        if battery:
            charge = min(100, max(0, 10 * round(battery["percent"] / 10)))
            suffix = "-charging" if battery["charging"] else ""
            icons["battery"] = (f"battery-level-{charge}{suffix}-symbolic", f'{battery["percent"]}%')
        for name, module in self.status.items():
            wanted = icons.get(name)
            if getattr(module, "icon_key", None) == wanted:
                continue
            module.icon_key = wanted
            replace_contents(module)
            if wanted:
                symbol, detail = wanted
                text = self.tr(*MOD_NAMES[name]) + (f" · {detail}" if detail else "")
                target = name if name in ("notifications", "power") else STATUS_DETAILS.get(name, "quick")
                control = button(text, lambda destination=target: self.open(destination, toggle=True), symbol, focus=False)
                if name == "power":
                    # The sheet opens under its button, wherever the module sits.
                    control = button(text, lambda owner=module: self.open("power", toggle=True, anchor=self.below(owner)),
                                     symbol, focus=False)
                    mark(control, "ml-power")
                module.add(control)
                module.show_all()

    def below(self, widget):
        """Anchor a top popup centred under a panel widget, in output-local coordinates."""
        point = widget.translate_coordinates(self.top, 0, 0)
        x = TOP_GAP + (point[0] if point else self.output["rect"]["width"] // 2) + widget.get_allocated_width() // 2
        return x, (8 if self.fullscreen else self.top_reserve() + 8), "below", "panel"

    def touch(self, _widget, event):
        kind = event.type
        sequence = event.get_event_sequence()
        if kind == Gdk.EventType.TOUCH_BEGIN:
            self.contacts.add(sequence)
            if len(self.contacts) != 1:
                self.cancel_gesture()
                return True
            self.gesture = DockGesture(self.profile)
            self.origin = (event.x, event.y)
            self.gesture_moved = False
            self.gesture_revealed = False
        elif sequence in self.contacts:
            if kind in (Gdk.EventType.TOUCH_UPDATE, Gdk.EventType.TOUCH_END) and self.gesture:
                dx, dy = event.x - self.origin[0], event.y - self.origin[1]
                self.gesture_moved |= abs(dx) >= 8 or abs(dy) >= 8
                self.gesture.update(dx, dy, time.monotonic())
            if kind == Gdk.EventType.TOUCH_UPDATE:
                self.update_gesture()
            if kind in (Gdk.EventType.TOUCH_END, Gdk.EventType.TOUCH_CANCEL):
                self.contacts.discard(sequence)
                if kind == Gdk.EventType.TOUCH_END and self.gesture:
                    result = self.gesture.state(time.monotonic())
                    tap = not self.gesture.cancelled and not self.gesture_moved
                    self.cancel_gesture(keep=bool(result))
                    if result or tap:
                        self.open(result or "dock")
                else:
                    self.cancel_gesture()
        return True

    def stop_hold(self):
        if self.gesture_source:
            GLib.source_remove(self.gesture_source)
            self.gesture_source = 0

    def hold_ready(self):
        self.gesture_source = 0
        self.update_gesture()
        return GLib.SOURCE_REMOVE

    def update_gesture(self):
        self.stop_hold()
        gesture = self.gesture
        if gesture is None:
            return
        now = time.monotonic()
        state = gesture.state(now)
        progress = gesture.progress()
        if state == "overview":
            self.open(state, preview=True)
        elif state == "dock" or (progress > 0 and self.desktop.duration(self)):
            self.open("dock", preview=True)
            if self.popup_preview and state == "dock":
                self.gesture_revealed = True
                self.animate_dock(1.0)
            elif self.popup_preview:
                self.stop_dock_motion()
                self.paint_dock(progress if self.gesture_revealed else 0.82 * progress)
        elif self.popup_preview:
            self.dismiss()
        if state is None and gesture.still is not None and not gesture.cancelled:
            delay = 1 + max(0, int((gesture.still + gesture.hold - now) * 1000))
            self.gesture_source = GLib.timeout_add(delay, self.hold_ready)

    def cancel_gesture(self, *, keep=False, immediate=False):
        self.stop_hold()
        self.gesture = None
        if self.popup_preview and not keep:
            self.dismiss(immediate=immediate)

    def window_key(self):
        return tuple(self.desktop.windows)

    def update_popup_windows(self):
        key = self.window_key()
        self.popup_key = key
        if self.popup_kind == "dock":
            self.fill_dock()
        elif self.popup_kind == "overview":
            self.fill_overview()

    def open(self, kind, *, toggle=False, preview=False, menu=None, anchor=None, back=False, standalone=False):
        active = self.desktop.active_popup
        if active and active != self:
            active.cancel_gesture(immediate=True)
            active.dismiss(immediate=True)
        if self.gesture is not None and not preview:
            self.cancel_gesture(immediate=True)
        same_anchor = not anchor or (self.popup_anchor and self.popup_anchor[3] == anchor[3]
                                     and (kind != "desktop-menu" or self.popup_anchor == anchor))
        if (self.popup and self.popup_kind == kind and same_anchor and (not menu or self.popup_menu_target[0].id == menu[0].id)
                and back == self.popup_back):
            if kind == "dock" and self.dock_closing:
                self.dock_closing = False
                self.popup_preview = preview
                if preview:
                    self.stop_dock_motion()
                else:
                    self.commit_popup()
            elif self.popup_closing:
                self.popup_closing = False
                self.popup_preview = preview
                self.fade_popup(1.0)
                if not preview:
                    self.commit_popup()
            elif toggle:
                self.dismiss()
            elif self.popup_preview and not preview:
                self.commit_popup()
            return
        self.dismiss(immediate=True)
        self.desktop.active_popup = self
        self.popup_kind = kind
        self.popup_menu_target = menu
        self.popup_anchor = anchor
        self.popup_back = back
        self.popup_preview = preview
        from_top = kind in DETAILS or kind in TOP_POPUPS
        anchors = ("TOP", "LEFT") if menu or anchor else ("TOP", "RIGHT") if from_top else ("BOTTOM",)
        keyboard = Layer.KeyboardMode.NONE if preview else Layer.KeyboardMode.EXCLUSIVE
        self.popup = layer(f"mainline-{kind}", self.monitor, Layer.Layer.OVERLAY, anchors, -1, keyboard)
        self.popup.connect("key-press-event", self.popup_key_pressed)
        self.popup_edge = Layer.Edge.TOP if from_top else Layer.Edge.BOTTOM
        if not menu and not anchor:
            self.position_popup()
        if from_top:
            Layer.set_margin(self.popup, Layer.Edge.RIGHT, 8)
        self.popup_body = mark(Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8), "ml-glass", "ml-chrome-glass")
        self.popup_focus = self.popup_body
        if kind == "dock":
            mark(self.popup_body, "ml-dock")
            overlay = Gtk.Overlay()
            self.dock_canvas = Gtk.DrawingArea()
            self.dock_canvas.connect("draw", self.draw_dock)
            overlay.add(self.dock_canvas)
            self.popup_body.set_valign(Gtk.Align.START)
            self.popup_body.connect("draw", self.draw_dock_contents)
            overlay.add_overlay(self.popup_body)
            self.popup.add(overlay)
        else:
            self.popup.add(self.popup_body)
        builds = {"dock": self.dock, "overview": self.overview, "launcher": self.launcher,
                  "quick": self.quick_settings, "notifications": self.notifications, "editor": self.editor,
                  "bindings": self.bindings, "window-menu": self.build_window_menu, "updates": self.updates,
                  "power": self.power_sheet, "desktop-menu": self.desktop_menu, "dock-menu": self.dock_menu}
        if kind in DETAILS:
            self.details = QuickDetails(self, kind, standalone)
            self.desktop.change_control(["radio-page", kind], self.details.error_text)
        else:
            builds[kind]()
        self.popup_body.show_all()
        if kind == "dock":
            self.size_dock()
            self.paint_dock(0.0)
        else:
            natural = self.popup_body.get_preferred_size()[1]
            self.popup.set_default_size(max(1, natural.width), max(1, natural.height))
            if menu or anchor:
                self.position_popup()
        self.popup.show_all()
        if kind != "dock":
            self.popup_body.set_opacity(0.18)
            self.fade_popup(1.0)
        check_input(self.popup, False)
        if not preview:
            self.commit_popup()

    def commit_popup(self):
        self.popup_preview = False
        Layer.set_keyboard_mode(self.popup, Layer.KeyboardMode.EXCLUSIVE)
        if self.popup_kind == "dock":
            self.animate_dock(1.0)
        else:
            check_input(self.popup, True)
        self.popup_focus.grab_focus()

    def position_popup(self):
        if self.popup_kind == "dock":
            Layer.set_margin(self.popup, Layer.Edge.BOTTOM, 0)
            if self.dock_canvas:
                self.size_dock()
            return
        if self.popup_anchor:
            x, y, mode, _ = self.popup_anchor
            rect = self.output["rect"]
            natural = self.popup_body.get_preferred_size()[1]
            top_limit = 8 if self.fullscreen else self.top_reserve() + 8
            bottom = 8 if self.fullscreen or mode == "above" else self.bottom_size[1] + 8
            left, top = ((x - natural.width // 2, y - natural.height) if mode == "above" else
                         (x - natural.width // 2, y) if mode == "below" else (x, y))
            left = max(8, min(left, rect["width"] - natural.width - 8))
            top = max(top_limit, min(top, rect["height"] - natural.height - bottom))
            Layer.set_margin(self.popup, Layer.Edge.LEFT, left)
            Layer.set_margin(self.popup, Layer.Edge.TOP, top)
            return
        if self.popup_menu_target:
            _, x, y = self.popup_menu_target
            rect = self.output["rect"]
            natural = self.popup_body.get_preferred_size()[1]
            top = 8 if self.fullscreen else self.top_reserve() + 8
            bottom = 8 if self.fullscreen else self.bottom_size[1] + 8
            left = max(8, min(x - rect["x"], rect["width"] - natural.width - 8))
            top = max(top, min(y - rect["y"], rect["height"] - natural.height - bottom))
            Layer.set_margin(self.popup, Layer.Edge.LEFT, left)
            Layer.set_margin(self.popup, Layer.Edge.TOP, top)
            return
        reserve = self.top_reserve() if self.popup_edge == Layer.Edge.TOP else self.bottom_size[1]
        thickness = 0 if self.fullscreen else reserve
        Layer.set_margin(self.popup, self.popup_edge, thickness + 8)
        if self.details:
            self.details.resize()
        elif self.update_view:
            self.update_view.resize()
        elif self.popup_kind == "quick" and self.quick_scroller:
            self.size_quick()
        elif self.launcher_grid:
            self.size_launcher()
            self.popup.resize(1, 1)

    def dock_inset(self):
        reserved = self.bottom_size[1]
        return (0 if self.fullscreen else reserved) + 8

    def size_dock(self):
        width = self.dock_width()
        height = max(64, self.popup_body.get_preferred_height()[1]) + self.dock_inset()
        self.dock_canvas.set_size_request(width, height)
        self.popup.set_default_size(width, height)
        if self.popup.get_mapped():
            self.popup.resize(width, height)

    def dock_rect(self):
        progress = self.dock_progress
        width, height = self.dock_canvas.get_allocated_width(), self.dock_canvas.get_allocated_height()
        start_width = min(width, self.edge.get_allocated_width())
        start_height = self.profile["handle"]
        span = start_width + (width - start_width) * progress
        thickness = start_height + (height - self.dock_inset() - start_height) * progress
        lift = self.dock_inset() * progress
        return (width - span) / 2, height - thickness - lift, span, thickness

    def draw_dock(self, _widget, cr):
        if self.dock_progress == 0:
            return False
        x, y, width, height = self.dock_rect()
        context = self.popup_body.get_style_context()
        Gtk.render_background(context, cr, x, y, width, height)
        Gtk.render_frame(context, cr, x, y, width, height)
        grip_alpha = max(0.0, 1 - self.dock_progress * 1.8)
        if grip_alpha:
            grip_width = min(width - 12, 65 + self.dock_progress * 36)
            cr.push_group()
            Gtk.render_background(self.grip.get_style_context(), cr,
                                  x + (width - grip_width) / 2, y + (height - 4) / 2, grip_width, 4)
            cr.pop_group_to_source()
            cr.paint_with_alpha(grip_alpha)
        return False

    def draw_dock_contents(self, widget, cr):
        # The background belongs to the growing outline. Keep the buttons at
        # their final size and clip their reveal to the outline.
        cr.save()
        x, y, width, height = self.dock_rect()
        radius = min(width / 2, height / 2, 26)
        cr.new_sub_path()
        cr.arc(x + width - radius, y + radius, radius, -pi / 2, 0)
        cr.arc(x + width - radius, y + height - radius, radius, 0, pi / 2)
        cr.arc(x + radius, y + height - radius, radius, pi / 2, pi)
        cr.arc(x + radius, y + radius, radius, pi, tau * .75)
        cr.close_path()
        cr.clip()
        widget.propagate_draw(self.dock_row, cr)
        cr.restore()
        return True

    def paint_dock(self, progress):
        self.dock_progress = progress
        self.edge.set_opacity(0.0 if progress else 1.0)
        self.popup_body.set_opacity(max(0.0, (progress - 0.95) / 0.05))
        self.dock_canvas.queue_draw()
        self.popup_body.queue_draw()

    def stop_dock_motion(self):
        if self.dock_motion:
            self.dock_canvas.remove_tick_callback(self.dock_motion)
            self.dock_motion = 0

    def animate_dock(self, target):
        if self.dock_motion and self.dock_target == target:
            return
        self.stop_dock_motion()
        self.dock_target = target
        start = self.dock_progress
        duration = self.desktop.duration(self) * abs(target - start) / 1000

        def finish():
            self.paint_dock(target)
            if self.dock_closing:
                self.dismiss(immediate=True)
            elif not self.popup_preview:
                check_input(self.popup, True, self.popup_body)

        if not duration or self.fullscreen:
            finish()
            return
        began = time.monotonic()

        def animate(_widget, _clock):
            elapsed = min(1.0, (time.monotonic() - began) / duration)
            if elapsed >= 1 or not self.desktop.duration(self):
                self.dock_motion = 0
                finish()
                return GLib.SOURCE_REMOVE
            eased = elapsed * elapsed * (3 - 2 * elapsed)
            self.paint_dock(start + (target - start) * eased)
            return GLib.SOURCE_CONTINUE

        self.dock_motion = self.dock_canvas.add_tick_callback(animate)

    def popup_key_pressed(self, _widget, event):
        if event.keyval == Gdk.KEY_Escape:
            self.cancel_gesture()
            self.dismiss()
            return True
        if (self.popup_menu_target or self.popup_anchor) and event.keyval in (Gdk.KEY_Up, Gdk.KEY_Down):
            direction = Gtk.DirectionType.TAB_BACKWARD if event.keyval == Gdk.KEY_Up else Gtk.DirectionType.TAB_FORWARD
            self.popup.child_focus(direction)
            return True
        return False

    def stop_popup_motion(self):
        if self.popup_motion:
            self.popup_body.remove_tick_callback(self.popup_motion)
            self.popup_motion = 0

    def fade_popup(self, target):
        self.stop_popup_motion()
        start = self.popup_body.get_opacity()
        duration = self.desktop.duration(self) * abs(target - start) / 1000

        def finish():
            if self.popup_closing:
                self.dismiss(immediate=True)
            else:
                self.popup_body.set_opacity(target)

        if not duration:
            finish()
            return
        began = time.monotonic()

        def animate(surface, _clock):
            progress = (time.monotonic() - began) / duration
            if progress >= 1 or not self.desktop.duration(self):
                self.popup_motion = 0
                finish()
                return GLib.SOURCE_REMOVE
            eased = progress * progress * (3 - 2 * progress)
            surface.set_opacity(start + (target - start) * eased)
            return GLib.SOURCE_CONTINUE

        self.popup_motion = self.popup_body.add_tick_callback(animate)

    def dismiss(self, *, immediate=False):
        self.release_keyboard_dock()
        if self.popup_kind == "overview":
            if self.preview_idle:
                GLib.source_remove(self.preview_idle)
                self.preview_idle = 0
            if self.desktop.overview_preview:
                self.desktop.overview_preview.clear()
            self.preview_wells.clear()
        if self.popup_kind == "dock" and self.dock_progress and not immediate and not self.fullscreen and self.desktop.duration(self):
            if not self.dock_closing:
                self.dock_closing = True
                Layer.set_keyboard_mode(self.popup, Layer.KeyboardMode.NONE)
                check_input(self.popup, False)
                self.animate_dock(0.0)
            return
        if (self.popup and self.popup_kind != "dock" and not immediate and
                not self.popup_preview and self.desktop.duration(self)):
            if not self.popup_closing:
                self.popup_closing = True
                Layer.set_keyboard_mode(self.popup, Layer.KeyboardMode.NONE)
                check_input(self.popup, False)
                self.fade_popup(0.0)
            return
        self.stop_popup_motion()
        self.stop_dock_motion()
        if self.dock_cue_update:
            GLib.source_remove(self.dock_cue_update)
            self.dock_cue_update = 0
        if self.popup:
            window = self.popup
            self.close_notices()
            if self.details:
                self.details.close()
                self.details = None
                if self.desktop.live:
                    self.desktop.change_control(["radio-page", "home"], lambda _: None)
            self.popup = None
            self.update_view = None
            self.quick_scroller = None
            self.launcher_grid = None
            self.refresh_launcher = None
            self.popup_menu_target = None
            self.popup_anchor = None
            self.popup_back = False
            self.popup_kind = ""
            self.popup_preview = False
            self.popup_closing = False
            self.dock_canvas = None
            self.dock_closing = False
            self.dock_progress = 0.0
            self.edge.set_opacity(1.0)
            if self.desktop.active_popup is self:
                self.desktop.active_popup = None
            window.destroy()
        if getattr(self, "edit_original", None) is not None:
            self.set_profile(self.edit_original)
            self.edit_original = None

    def destroy(self):
        self.cancel_gesture(immediate=True)
        self.dismiss(immediate=True)
        self.top.destroy()
        self.handle.destroy()
        self.wall.destroy()
        if self.dock_shadow:
            self.dock_shadow.destroy()
            self.dock_shadow = None

    def set_dock_tooltip(self):
        title = self.tr("Open dock", "Відкрити док")
        shortcut = self.desktop.shortcuts.get("dock")
        self.edge.set_tooltip_text(f"{title} ({shortcut})" if shortcut else title)

    def close_button(self):
        return mark(button(self.tr("Close", "Закрити", "Schließen"), self.dismiss, "close"), "ml-close")

    def heading(self, text, action=None):
        row = Gtk.Box(spacing=8)
        if self.popup_back:
            # Opened from Quick settings: return there like the Wi-Fi page.
            back = mark(button(self.tr("Quick settings", "Швидкі налаштування"), lambda: self.open("quick"),
                               "go-previous-symbolic"), "ml-detail-control", "ml-header-action")
            back.set_valign(Gtk.Align.CENTER)
            row.pack_start(back, False, False, 0)
        row.pack_start(mark(label(text, xalign=0), "ml-heading"), True, True, 0)
        if action:
            row.pack_start(action, False, False, 0)
        row.pack_end(self.close_button(), False, False, 0)
        self.popup_body.pack_start(row, False, False, 0)
        return row

    def sheet_heading(self, text, glyph, action=None):
        heading = mark(self.heading(text, action), "ml-detail-heading")
        symbol = mark(icon(glyph, 22), "ml-chrome-glyph")
        heading.pack_start(symbol, False, False, 0)
        heading.reorder_child(symbol, 1 if self.popup_back else 0)
        close = mark(heading.get_children()[-1], "ml-detail-control", "ml-header-action")
        close.set_valign(Gtk.Align.CENTER)
        if action:
            action.set_valign(Gtk.Align.CENTER)
        return heading

    # Context panels: the desktop, dock items. They are layer surfaces placed
    # inside the output, so they never open below the bottom edge.
    def context_panel(self, title=None):
        mark(self.popup_body, "ml-context")
        self.popup_body.set_spacing(1)
        self.popup_body.set_size_request(min(260, self.output["rect"]["width"] - 16), -1)
        if title:
            self.popup_body.add(mark(label(title, xalign=0, ellipsize=Pango.EllipsizeMode.END, max_width_chars=26),
                                     "ml-context-title"))
        self.popup_focus = None

    def context_item(self, title, symbol, action, *, danger=False, sensitive=True):
        def run():
            self.dismiss(immediate=True)
            action()

        item = mark(button(title, run, symbol, show_label=True), "ml-context-item")
        item.get_child().set_spacing(10)
        if danger:
            mark(item, "ml-danger")
        item.set_sensitive(sensitive)
        self.popup_body.add(item)
        if self.popup_focus is None and sensitive:
            self.popup_focus = item
        return item

    def context_separator(self):
        children = self.popup_body.get_children()
        if children and "ml-context-separator" not in children[-1].get_style_context().list_classes():
            self.popup_body.add(mark(Gtk.Box(), "ml-context-separator"))

    def safe_launch(self, key):
        try:
            self.desktop.launch(self, key)
        except UI_ERRORS as error:
            print(f"mainline-shell: launch {key}: {error}", file=sys.stderr)

    def desktop_menu(self):
        self.popup.get_accessible().set_name(self.tr("Desktop", "Робочий стіл"))
        self.context_panel()
        self.context_item(self.tr("Terminal", "Термінал"), "terminal", lambda: self.safe_launch("terminal"))
        self.context_item(self.tr("Files", "Файли"), "folder", lambda: self.safe_launch("files"))
        self.context_separator()
        self.context_item(self.tr("Applications", "Програми"), "stack", lambda: self.open("launcher"))
        self.context_item(self.tr("Windows", "Вікна"), "restore", lambda: self.open("overview"))
        self.context_separator()
        self.context_item(self.tr("Change wallpaper…", "Змінити шпалери…"), "wallpaper",
                          lambda: self.safe_launch("settings"))
        self.context_item(self.tr("Displays…", "Дисплеї…"), "monitor", lambda: self.safe_launch("settings"))
        self.context_item(self.tr("Configure panel", "Налаштувати панель"), "panel", lambda: self.open("editor"))
        self.context_item(self.tr("Keyboard shortcuts", "Клавіатурні скорочення"), "keyboard",
                          lambda: self.open("bindings"))
        self.context_separator()
        self.context_item(self.tr("Settings", "Налаштування"), "sliders", lambda: self.safe_launch("settings"))

    def dock_menu(self):
        key = self.popup_anchor[3]
        group = self.dock_groups().get(key, []) if key != "windows" else []
        if key in DOCK_QUICK_ACTIONS:
            en, uk, _ = DOCK_QUICK_ACTIONS[key]
            name = self.tr(en, uk)
        elif key == "windows":
            name = self.tr("Windows", "Вікна")
        else:
            name = self.desktop.app_details(key, group[0] if group else None)[0]
        self.popup.get_accessible().set_name(self.tr(f"{name} actions", f"Дії «{name}»"))
        self.context_panel(name)
        for window in group[:8]:
            self.context_item(window.title or name, "restore", lambda target=window: self.activate_window(target))
        self.context_separator()
        launchable = key in BUILTINS or key in self.desktop.apps or key == "home"
        if key == "apps":
            self.context_item(self.tr("Open", "Відкрити"), "stack", lambda: self.open("launcher"))
        elif key == "windows":
            self.context_item(self.tr("Open", "Відкрити"), "restore", lambda: self.open("overview"))
        elif launchable and group:
            self.context_item(self.tr("New window", "Нове вікно"), "window-new", lambda: self.safe_launch(key))
        elif launchable:
            self.context_item(self.tr("Open", "Відкрити"), "window-new", lambda: self.safe_launch(key))
        if group:
            title = (self.tr("Close window", "Закрити вікно") if len(group) == 1
                     else self.tr(f"Close {len(group)} windows", f"Закрити вікна ({len(group)})"))
            self.context_item(title, "close", lambda: [self.desktop.change_window(w, "close") for w in group],
                              danger=True)
        if key in BUILTINS or key in self.desktop.apps:
            pinned = key in self.desktop.profiles.pins()
            self.context_item(self.tr("Unpin from dock", "Відкріпити з дока") if pinned else self.tr("Pin to dock", "Закріпити в доці"),
                              "pin", lambda: self.pin_entry(key, not pinned))
        self.context_separator()
        self.context_item(self.tr("Configure panel", "Налаштувати панель"), "panel", lambda: self.open("editor"))

    def power_sheet(self):
        title = self.tr("Power", "Живлення")
        self.popup.get_accessible().set_name(title)
        mark(self.popup_body, "ml-power-sheet")
        self.popup_body.set_size_request(min(380, self.output["rect"]["width"] - 20), -1)
        self.sheet_heading(title, "power")
        self.power_confirm = None
        self.power_view = None
        self.power_rows = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8, margin_start=2, margin_end=2,
                                  margin_bottom=2)
        self.popup_body.add(self.power_rows)
        self.power_error = mark(label(wrap=True, xalign=0, max_width_chars=40), "ml-muted")
        self.power_error.set_no_show_all(True)
        self.popup_body.add(self.power_error)
        self.popup_focus = None
        self.render_power()

    def power_choices(self):
        device = self.desktop.device
        session = device.get("power") or {}
        unavailable = self.tr("Unavailable in this session", "Недоступно в цьому сеансі")
        return (
            ("lock", self.tr("Lock session", "Заблокувати"), "lock", "sky", True, None),
            ("suspend", self.tr("Suspend", "Сон"), "moon", "lavender", bool(device.get("sleep")), None),
            ("logout", self.tr("Log out", "Вийти"), "logout", "apricot", bool(session.get("logout")),
             (self.tr("Log out of this session?", "Вийти із цього сеансу?"),
              self.tr("Save your work in open applications before continuing.",
                      "Перш ніж продовжити, збережіть роботу у відкритих програмах."))),
            ("restart", self.tr("Restart", "Перезапустити"), "refresh", "aqua", bool(session.get("restart")),
             (self.tr("Restart the computer?", "Перезапустити комп’ютер?"),
              self.tr("Open applications will close. Save your work first.",
                      "Відкриті програми буде закрито. Спершу збережіть роботу."))),
            ("off", self.tr("Power off", "Вимкнути"), "power", "rose", bool(session.get("off")),
             (self.tr("Power off the computer?", "Вимкнути комп’ютер?"),
              self.tr("Open applications will close. Save your work first.",
                      "Відкриті програми буде закрито. Спершу збережіть роботу."))),
        ), unavailable

    def render_power(self):
        choices, unavailable = self.power_choices()
        view = (tuple(choice[4] for choice in choices), self.power_confirm)
        if view == self.power_view:
            return
        self.power_view = view
        focused = getattr(self.popup.get_focus(), "power_key", None)
        replace_contents(self.power_rows)
        targets = {}
        for key, title, glyph, tint, available, confirm in choices:
            row = mark(Gtk.Button(), "ml-button", "ml-chrome-tile", "ml-power-row", "ml-" + tint)
            row.power_key = key
            row.get_accessible().set_name(title)
            contents = Gtk.Box(spacing=12)
            contents.pack_start(mark(icon(glyph, 22), "ml-chrome-glyph"), False, False, 0)
            words = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, valign=Gtk.Align.CENTER)
            words.add(mark(label(title, xalign=0), "ml-detail-title"))
            if not available:
                words.add(mark(label(unavailable, xalign=0, ellipsize=Pango.EllipsizeMode.END), "ml-muted"))
            contents.pack_start(words, True, True, 0)
            contents.pack_end(mark(icon("chevron-up" if self.power_confirm == key else "chevron", 18),
                                   "ml-chrome-glyph"), False, False, 0)
            row.add(contents)
            row.set_sensitive(available)
            row.connect("clicked", lambda _, action=key, ask=confirm: self.power_pressed(action, ask))
            self.power_rows.add(row)
            targets[key] = row
            if confirm and self.power_confirm == key:
                question, detail = confirm
                card = mark(Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6),
                            "ml-chrome-tile", "ml-power-confirm", "ml-" + tint)
                card.add(mark(label(question, xalign=0, wrap=True, max_width_chars=34), "ml-detail-title"))
                card.add(mark(label(detail, xalign=0, wrap=True, max_width_chars=40), "ml-muted"))
                actions = Gtk.Box(spacing=8, halign=Gtk.Align.END)
                cancel = mark(button(self.tr("Cancel", "Скасувати"), lambda: self.power_pressed(None, None)),
                              "ml-detail-control")
                cancel.power_key = "cancel"
                accept = mark(button(title, lambda action=key: self.power_run(action)), "ml-detail-control", "ml-primary")
                accept.get_accessible().set_name(self.tr(f"Confirm: {title}", f"Підтвердити: {title}"))
                accept.power_key = "confirm"
                actions.add(cancel)
                actions.add(accept)
                card.add(actions)
                self.power_rows.add(card)
                targets["cancel"], targets["confirm"] = cancel, accept
        self.power_rows.show_all()
        target = targets.get(focused) or targets.get("cancel") or next(
            (row for row in self.power_rows.get_children() if row.get_sensitive()), None)
        if self.popup_focus is None:
            self.popup_focus = target or self.popup_body
        elif target is not None and self.popup.get_mapped():
            target.grab_focus()
        if self.popup.get_mapped():
            natural = self.popup_body.get_preferred_size()[1]
            self.popup.resize(max(1, natural.width), max(1, natural.height))

    def power_pressed(self, action, confirm):
        self.power_error.set_text("")
        self.power_error.hide()
        if confirm is None and action is not None:
            self.power_run(action)
            return
        self.power_confirm = None if action == self.power_confirm else action
        self.render_power()

    def power_run(self, action):
        def failed(message):
            if self.popup_kind == "power":
                self.power_error.set_text(message)
                self.power_error.show()

        if action == "lock":
            try:
                subprocess.Popen(["mainline-shell", "--lock"], stdin=subprocess.DEVNULL, start_new_session=True)
            except OSError:
                failed(self.tr("Could not start screen lock", "Не вдалося запустити блокування екрана"))
                return
            self.dismiss()
            return
        self.power_confirm = None
        self.render_power()
        words = ["sleep", "suspend"] if action == "suspend" else ["power", action]
        self.desktop.change_control(words, failed)
        if action == "suspend":
            self.dismiss()

    def refresh_power(self):
        if self.popup_kind == "power" and not self.popup_closing:
            self.render_power()

    def context(self, widget, options):
        widget.add_events(Gdk.EventMask.BUTTON_PRESS_MASK)

        def open_menu(_item, event=None):
            if event is not None and event.button != 3:
                return False
            menu = Gtk.Menu()
            for title, action in options():
                item = Gtk.MenuItem(label=title)
                item.connect("activate", lambda _, use=action: use())
                menu.append(item)
            menu.show_all()
            if event is None:
                menu.popup_at_widget(widget, Gdk.Gravity.SOUTH_WEST, Gdk.Gravity.NORTH_WEST, None)
            else:
                menu.popup_at_pointer(event)
            return True

        widget.connect("button-press-event", open_menu)
        widget.connect("popup-menu", open_menu)

    def pin_entry(self, key, enable):
        pins = self.desktop.profiles.pins()
        if enable and key not in pins:
            pins.append(key)
        elif not enable and key in pins:
            pins.remove(key)
        self.desktop.profiles.write(pins=pins)
        for bar in self.desktop.bars.values():
            if bar.fixed_dock or bar.popup_kind == "dock":
                bar.fill_dock()

    def dock(self):
        self.popup_focus = self.build_dock(self.popup_body)

    def updates(self):
        self.update_view = UpdateView(self)
        self.popup_focus = self.update_view.close
        self.desktop.start_update()
        self.update_view.refresh(self.desktop.update_state, self.desktop.update_busy, self.desktop.update_error)

    def toggle_keyboard_dock(self):
        if self.dock_keyboard:
            self.release_keyboard_dock()
            return
        if active := self.desktop.active_popup:
            active.cancel_gesture(immediate=True)
            active.dismiss(immediate=True)
        self.desktop.active_popup = self
        self.dock_keyboard = True
        # Reuse the dock and its reservation. Overlay keyboard focus also lets
        # the compositor route an outside click through the popup dismissal path.
        Layer.set_layer(self.handle, Layer.Layer.OVERLAY)
        Layer.set_keyboard_mode(self.handle, Layer.KeyboardMode.EXCLUSIVE)
        self.handle.set_focus_visible(True)
        self.dock_controls[0].grab_focus()

    def release_keyboard_dock(self):
        if not self.dock_keyboard:
            return
        self.dock_keyboard = False
        self.desktop.active_popup = None
        Layer.set_keyboard_mode(self.handle, Layer.KeyboardMode.ON_DEMAND)
        Layer.set_layer(self.handle, Layer.Layer.TOP)

    def dock_focus_changed(self, window, _property):
        if not window.has_toplevel_focus():
            self.release_keyboard_dock()

    def dock_key_pressed(self, _window, event):
        if self.dock_keyboard and event.keyval == Gdk.KEY_Escape:
            self.release_keyboard_dock()
            return True
        return False

    def build_dock(self, body):
        self.dock_body = body
        self.dock_target_width = 0
        self.dock_restore_offset = None
        self.dock_active_id = None
        self.dock_reveal_key = None
        self.dock_shown_keys = None
        self.dock_row = Gtk.Box(spacing=8)
        launch = button(self.tr("Search apps (Super+Space)", "Пошук програм (Super+Space)"),
                        lambda: self.open("launcher"), "search", show_label=True)
        mark(launch, "ml-dock-search")
        launch.set_valign(Gtk.Align.CENTER)
        launch.set_size_request(-1, 44)
        self.dock_search_label = launch.get_child().get_children()[-1]
        self.dock_search_label.set_no_show_all(True)
        self.dock_row.pack_start(launch, False, False, 0)
        self.dock_row.pack_start(mark(Gtk.Box(), "ml-dock-separator"), False, False, 0)
        self.dock_flow = mark(Gtk.Box(spacing=6), "ml-dock-flow")
        self.scroller = mark(Gtk.ScrolledWindow(), "ml-scroll")
        self.scroller.set_policy(Gtk.PolicyType.EXTERNAL, Gtk.PolicyType.NEVER)
        self.scroller.set_kinetic_scrolling(True)
        self.scroller.set_propagate_natural_width(False)
        self.scroller.add(self.dock_flow)
        self.dock_row.pack_start(self.scroller, True, True, 0)
        self.adjust = self.scroller.get_hadjustment()
        self.before = button(self.tr("Previous dock items", "Попередні елементи дока"), lambda: self.dock_scroll(-1), "go-previous-symbolic")
        self.after = button(self.tr("More dock items", "Більше елементів дока"), lambda: self.dock_scroll(1), "go-next-symbolic")
        for cue in (self.before, self.after):
            cue.get_child().show()
            cue.set_size_request(36, 44)
            cue.set_valign(Gtk.Align.CENTER)
            cue.set_no_show_all(True)
        self.dock_row.pack_start(self.before, False, False, 0)
        self.dock_row.reorder_child(self.before, 2)
        self.dock_row.pack_start(self.after, False, False, 0)
        # The overview is a dock tile with a visible caption. A GTK tooltip at
        # the bottom edge would be placed below the output.
        overview = self.dock_tile("windows", self.tr("Windows", "Вікна"), "restore", "lavender")
        overview.get_accessible().set_name(self.tr("Windows (Super+Tab)", "Вікна (Super+Tab)"))
        overview.connect("clicked", lambda _: self.open("overview"))
        mark(overview, "ml-dock-overview")
        self.dock_menu_handlers(overview, "windows")
        self.dock_overview = overview
        self.dock_row.pack_end(overview, False, False, 0)
        self.dock_controls = launch, overview
        for control in (launch, self.before, self.after):
            control.set_has_tooltip(False)
        self.adapt_dock_controls()
        body.pack_start(self.dock_row, False, False, 0)
        body.connect("size-allocate", self.scroll_cues)
        self.adjust.connect("changed", self.scroll_cues)
        self.adjust.connect("value-changed", self.scroll_cues)
        self.scroller.add_events(Gdk.EventMask.SCROLL_MASK | Gdk.EventMask.SMOOTH_SCROLL_MASK)
        self.scroller.connect("scroll-event", self.wheel)
        self.fill_dock()
        return launch

    def dock_tile(self, key, name, symbol, tint, app=None):
        item = mark(Gtk.Button(), "ml-button", "ml-dock-item", "ml-chrome-tile", "ml-" + tint)
        item.dock_key = key
        item.set_size_request(DOCK_ITEM_WIDTHS[self.profile["density"]], DOCK_ITEM_HEIGHT)
        item.set_valign(Gtk.Align.CENTER)
        item.get_accessible().set_name(name)
        contents = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=1, valign=Gtk.Align.CENTER)
        glyph = app_icon(app, symbol, size=22)
        if app is None or app.get_icon() is None:
            mark(glyph, "ml-chrome-glyph")
            # Room for the hover lift without changing the item size.
            glyph.set_size_request(30, 26)
            GlyphMotion(item, glyph, lambda: bool(self.desktop.duration(self)))
        contents.add(glyph)
        contents.add(label(name, ellipsize=Pango.EllipsizeMode.END, max_width_chars=4))
        item.dock_dot = mark(Gtk.Box(halign=Gtk.Align.CENTER), "ml-dot")
        contents.add(item.dock_dot)
        item.add(contents)
        return item

    def adapt_dock_controls(self):
        self.dock_search_label.set_visible(self.output["rect"]["width"] >= DOCK_SEARCH_LABEL_MIN_WIDTH)

    def dock_width(self):
        self.adapt_dock_controls()
        cues = self.before, self.after
        spacing = self.dock_row.get_spacing()
        # Measure the complete row with its CSS and controls. Substitute the
        # unscrolled item width and leave out the arrows when testing for fit.
        cue_width = sum(cue.get_preferred_width()[1] + spacing for cue in cues if cue.get_visible())
        natural = (self.dock_body.get_preferred_width()[1] - self.scroller.get_preferred_width()[1]
                   - cue_width + self.dock_flow.get_preferred_width()[1])
        available = max(1, self.output["rect"]["width"] - 24)
        self.dock_target_width = min(natural, available)
        for cue in cues:
            cue.set_visible(natural > available)
        return self.dock_target_width

    def scroll_cues(self, *_):
        # Width and arrow changes can leave the scroller's adjustment at its
        # previous allocation until GTK lays out the new row.
        if (self.fixed_dock or self.popup_kind == "dock") and not self.dock_cue_update:
            self.dock_cue_update = GLib.idle_add(self.apply_scroll_cues)

    def apply_scroll_cues(self):
        self.dock_cue_update = 0
        if not self.fixed_dock and self.popup_kind != "dock":
            return GLib.SOURCE_REMOVE
        if self.dock_body.get_allocated_width() != self.dock_target_width:
            return GLib.SOURCE_REMOVE
        page = self.adjust.get_page_size()
        # GtkViewport allocates the item strip or the full page, whichever is
        # wider. Its old bounds cannot safely restore scroll or reveal focus.
        if page <= 1 or self.adjust.get_upper() != max(page, self.dock_flow.get_preferred_width()[1]):
            return GLib.SOURCE_REMOVE
        if self.dock_restore_offset is not None:
            offset, self.dock_restore_offset = self.dock_restore_offset, None
            self.adjust.set_value(offset)
        if self.dock_reveal_key is not None:
            key, self.dock_reveal_key = self.dock_reveal_key, None
            window = self.handle if self.fixed_dock else self.popup
            focus = window.get_focus() if window.has_toplevel_focus() else None
            items = self.dock_flow.get_children()
            target = focus if focus in items else next((item for item in items if item.dock_key == key), None)
            if target is not None:
                self.reveal_item(target)
        value = self.adjust.get_value()
        maximum = self.adjust.get_upper() - self.adjust.get_page_size()
        self.before.set_sensitive(value > 1)
        self.after.set_sensitive(value < maximum - 1)
        return GLib.SOURCE_REMOVE

    def dock_scroll(self, direction):
        advance = max(80, self.adjust.get_page_size() * .7)
        self.adjust.set_value(self.adjust.get_value() + direction * advance)

    def wheel(self, _widget, event):
        smooth, dx, dy = event.get_scroll_deltas()
        if not smooth:
            displacement = -1 if event.direction in (Gdk.ScrollDirection.UP, Gdk.ScrollDirection.LEFT) else 1
        else:
            displacement = dx if abs(dx) >= abs(dy) else dy
        if not displacement or self.adjust.get_upper() <= self.adjust.get_page_size():
            return False
        self.adjust.set_value(self.adjust.get_value() + displacement * 56)
        return True

    def reveal_item(self, widget, event=None):
        # The focused button is in the scroller's logical coordinate system,
        # regardless of the scale of the output under it.
        point = widget.translate_coordinates(self.dock_flow, 0, 0)
        if point is not None:
            start, _ = point
            self.adjust.clamp_page(start, start + widget.get_allocated_width())
        return False

    def dock_arrows(self, widget, event):
        if event.keyval not in (Gdk.KEY_Left, Gdk.KEY_Right):
            return False
        items = self.dock_flow.get_children()
        offset = -1 if event.keyval == Gdk.KEY_Left else 1
        items[(items.index(widget) + offset) % len(items)].grab_focus()
        return True

    def fixed_dock_snapshot(self):
        return tuple((w.id, w.title, w.app, w.output, w.focused) for w in self.desktop.windows)

    def fill_dock(self):
        window = self.handle if self.fixed_dock else self.popup
        previous = window.get_focus() if window else None
        keep_key = getattr(previous, "dock_key", None)
        if self.dock_restore_offset is None:
            self.dock_restore_offset = self.adjust.get_value()
        # A background window update must preserve the user's scroll position.
        active = next((w for w in self.desktop.windows if w.output == self.name and w.focused), None)
        active_id = active.id if active else None
        if active_id != self.dock_active_id:
            self.dock_active_id = active_id
            self.dock_reveal_key = self.desktop.app_key(active) if active else None
        replace_contents(self.dock_flow)
        pinned = [key for key in self.desktop.profiles.pins() if key in BUILTINS or key in self.desktop.apps]
        groups = self.dock_groups()
        if self.fixed_dock:
            self.fixed_dock_key = self.fixed_dock_snapshot()
        else:
            self.popup_key = self.window_key()
        keys = list(dict.fromkeys([*DOCK_QUICK_ACTIONS, *pinned, *groups]))
        # Items that join an existing dock fade in. The first fill appears at once.
        appearing = set(keys) - self.dock_shown_keys if self.dock_shown_keys is not None else set()
        self.dock_shown_keys = set(keys)
        for key in keys:
            group = groups.get(key, [])
            if key in DOCK_QUICK_ACTIONS:
                en, uk, symbol = DOCK_QUICK_ACTIONS[key]
                name, app = self.tr(en, uk), None
            else:
                name, symbol, app = self.desktop.app_details(key, group[0] if group else None)
            item = self.dock_tile(key, name, symbol, DOCK_TINTS.get(key, "sky"), app)
            state = "ml-active" if any(window.focused for window in group) else "ml-running" if group else ""
            if state:
                mark(item.dock_dot, state)
                mark(item, state)
            item.connect("clicked", self.dock_item, key, group)
            item.connect("focus-in-event", self.reveal_item)
            item.connect("key-press-event", self.dock_arrows)
            self.dock_menu_handlers(item, key)
            self.dock_flow.pack_start(item, False, False, 0)
            if key in appearing:
                self.fade_in(item)
            if key == keep_key:
                item.grab_focus()
        self.dock_flow.show_all()
        if self.dock_body.get_visible():
            if self.fixed_dock:
                self.resize_bottom()
            else:
                self.size_dock()
            self.scroll_cues()

    def dock_groups(self):
        groups = {}
        for window in self.desktop.windows:
            if window.output in (self.name, ""):
                groups.setdefault(self.desktop.app_key(window), []).append(window)
        return groups

    def fade_in(self, widget):
        duration = self.desktop.duration(self) / 1000
        if not duration:
            return
        widget.set_opacity(0.0)
        began = time.monotonic()

        def step(target, _clock):
            progress = min(1.0, (time.monotonic() - began) / max(.12, duration * 1.2))
            target.set_opacity(progress * progress * (3 - 2 * progress))
            return GLib.SOURCE_CONTINUE if progress < 1 else GLib.SOURCE_REMOVE

        widget.add_tick_callback(step)

    def resize_dock_items(self):
        # Keep the existing buttons, focus and scroll adjustment. Only the
        # horizontal density changes, leaving panel reservations stable.
        width = DOCK_ITEM_WIDTHS[self.profile["density"]]
        window = self.handle if self.fixed_dock else self.popup
        focus = window.get_focus() if window.has_toplevel_focus() else None
        for item in [*self.dock_flow.get_children(), self.dock_overview]:
            item.set_size_request(width, DOCK_ITEM_HEIGHT)
            if item is focus and item is not self.dock_overview:
                self.dock_reveal_key = item.dock_key

    def activate_window(self, window):
        self.dismiss()
        self.desktop.change_window(window, "focus")

    def dock_item(self, widget, key, group):
        if key == "apps":
            self.open("launcher")
        elif not group:
            self.desktop.launch(self, key)
        elif len(group) == 1:
            self.activate_window(group[0])
        else:
            self.open_dock_menu(widget, key)

    def dock_menu_handlers(self, item, key):
        item.add_events(Gdk.EventMask.BUTTON_PRESS_MASK)

        def pressed(widget, event):
            if event.button != 3 or event.type != Gdk.EventType.BUTTON_PRESS:
                return False
            self.open_dock_menu(widget, key)
            return True

        item.connect("button-press-event", pressed)
        item.connect("popup-menu", lambda widget: self.open_dock_menu(widget, key) or True)

    def widget_origin(self, widget):
        """Output-local logical position of a widget on a bottom-centred layer surface."""
        toplevel = widget.get_toplevel()
        point = widget.translate_coordinates(toplevel, 0, 0)
        rect = self.output["rect"]
        if point is None:
            return rect["width"] // 2, rect["height"] - 80
        left = (rect["width"] - toplevel.get_allocated_width()) // 2
        top = rect["height"] - toplevel.get_allocated_height()
        return left + point[0], top + point[1]

    def open_dock_menu(self, widget, key):
        x, y = self.widget_origin(widget)
        self.open("dock-menu", anchor=(x + widget.get_allocated_width() // 2, y - 8, "above", key))

    def overview(self):
        self.popup.get_accessible().set_name(self.tr("Window overview", "Огляд вікон"))
        mark(self.popup_body, "ml-overview")
        all_screens = Gtk.ToggleButton(label=self.tr("All displays", "Усі екрани"))
        heading = self.heading(self.tr("Windows", "Вікна"),
                               mark(all_screens, "ml-button", "ml-detail-control", "ml-chrome-tile", "ml-sky"))
        mark(heading, "ml-detail-heading")
        glyph = mark(icon("home-grid", 22), "ml-chrome-glyph")
        heading.pack_start(glyph, False, False, 0)
        heading.reorder_child(glyph, 0)
        close = mark(heading.get_children()[-1], "ml-detail-control")
        for control in (all_screens, close):
            control.set_valign(Gtk.Align.CENTER)
        self.overview_all = all_screens
        all_screens.connect("toggled", lambda _: self.fill_overview())
        self.overview_scroller = mark(Gtk.ScrolledWindow(), "ml-scroll")
        self.overview_scroller.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        self.overview_scroller.get_vadjustment().connect("value-changed", self.queue_overview_preview)
        self.popup.connect("map", self.queue_overview_preview)
        self.popup.connect("size-allocate", self.queue_overview_preview)
        self.cards = Gtk.FlowBox(selection_mode=Gtk.SelectionMode.NONE, homogeneous=True,
                                 column_spacing=12, row_spacing=12, margin_start=2, margin_end=2, margin_bottom=4,
                                 min_children_per_line=1, max_children_per_line=3)
        self.overview_scroller.add(self.cards)
        self.popup_body.pack_start(self.overview_scroller, True, True, 0)
        self.overview_feedback = mark(label(wrap=True, xalign=0), "ml-muted")
        self.overview_feedback.set_no_show_all(True)
        self.popup_body.pack_start(self.overview_feedback, False, False, 0)
        self.popup_focus = all_screens
        self.overview_actions = {}
        self.fill_overview()

    def size_overview(self):
        rect = self.output["rect"]
        width = max(1, min(980, rect["width"] - 24))
        self.popup_body.set_size_request(width, -1)
        height = self.cards.get_preferred_height_for_width(max(1, width - 26))[1]
        limit = max(48, rect["height"] - self.bottom_size[1] - 116)
        self.overview_scroller.set_min_content_height(min(height, limit))
        if self.popup.get_mapped():
            natural = self.popup_body.get_preferred_size()[1]
            self.popup.resize(max(1, natural.width), max(1, natural.height))

    def queue_overview_preview(self, *_):
        if self.desktop.overview_preview and not self.preview_idle and not self.popup_closing:
            self.preview_idle = GLib.idle_add(self.update_overview_preview)

    def update_overview_preview(self):
        self.preview_idle = 0
        if self.popup_kind != "overview" or self.popup_closing or not self.popup.get_mapped():
            return GLib.SOURCE_REMOVE
        viewport = self.overview_scroller.get_child()
        origin = viewport.translate_coordinates(self.popup, 0, 0)
        if origin is None:
            return GLib.SOURCE_REMOVE
        left, top = origin
        right = left + viewport.get_allocated_width()
        bottom = top + viewport.get_allocated_height()
        slots = []
        for window, well in self.preview_wells.items():
            point = well.translate_coordinates(self.popup, 0, 0)
            if point is None:
                continue
            x, y = point
            width, height = well.get_allocated_width(), well.get_allocated_height()
            if x >= left and y >= top and x + width <= right and y + height <= bottom:
                slots.append((window, x, y, width, height))
        self.desktop.overview_preview.update(self.popup.get_window(), slots)
        return GLib.SOURCE_REMOVE

    def build_window_menu(self):
        window, _, _ = self.popup_menu_target
        self.popup.set_focus_visible(True)
        self.popup.get_accessible().set_name(self.tr("Window actions", "Дії з вікном"))
        mark(self.popup_body, "ml-overview", "ml-window-menu", "ml-context")
        self.popup_body.set_size_request(max(1, min(260, self.output["rect"]["width"] - 16)), -1)
        title = mark(label(window.title, xalign=0, ellipsize=Pango.EllipsizeMode.END, max_width_chars=24), "ml-heading")
        self.popup_body.add(title)

        def act(change):
            self.desktop.change_window(window, change)
            self.dismiss()

        actions = [("minimize", "Minimize", "Згорнути", "minimize")]
        if window.fullscreen:
            actions.append(("fullscreen", "Exit fullscreen", "Вийти з повноекранного режиму", "restore"))
        elif window.maximized:
            actions.append(("maximize", "Restore size", "Відновити розмір", "restore"))
        else:
            actions.append(("maximize", "Maximize", "Розгорнути", "maximize"))
        actions.append(("close", "Close", "Закрити", "close"))
        for change, en, uk, symbol in actions:
            action = self.caption_action(window, en, uk, symbol, lambda change=change: act(change), show_label=True)
            mark(action, "ml-context-item")
            if change == "close":
                mark(action, "ml-danger")
            self.popup_body.add(action)
            if change == "minimize":
                self.popup_focus = action

    def caption_action(self, window, en, uk, symbol, activate, *, show_label=False):
        tooltip = "Restore size" if en == "Restore size of" else en
        action = mark(button(self.tr(tooltip, uk), activate, f"caption-{symbol}", show_label=show_label),
                      "ml-detail-control")
        action.get_accessible().set_name(self.tr(f"{en} {window.title}", f"{uk} «{window.title}»"))
        return action

    def overview_action(self, window, change, en, uk, symbol):
        def activate():
            applied = self.desktop.change_window(window, change)
            failed_snap = change in ("snap-left", "snap-right") and applied is False
            if failed_snap:
                self.overview_feedback.set_text(self.tr("This window could not fit in that half of the display.",
                                                        "Це вікно не помістилося в цій половині екрана."))
            self.overview_feedback.set_visible(failed_snap)

        action = self.caption_action(window, en, uk, symbol, activate)
        self.overview_actions[window.id, change] = action
        return action

    def fill_overview(self):
        focused = self.popup.get_focus()
        previous = next((key for key, widget in self.overview_actions.items() if widget == focused), None)
        self.overview_actions.clear()
        self.preview_wells.clear()
        replace_contents(self.cards)
        self.popup_key = self.window_key()
        windows = [window for window in self.desktop.windows
                   if window.output in (self.name, "") or self.overview_all.get_active()]
        for window in windows:
            key = self.desktop.app_key(window)
            _, symbol, app = self.desktop.app_details(key, window)
            card = mark(Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6), "ml-overview-card",
                        "ml-chrome-tile", "ml-" + DOCK_TINTS.get(key, "lavender"))
            if window.focused:
                mark(card, "ml-current-window")
            actions = Gtk.Box(spacing=5)
            activate = mark(button(window.title, lambda target=window: self.activate_window(target), symbol, show_label=True),
                            "ml-detail-control", "ml-overview-activate", "ml-flat")
            title = window.title
            activate.set_tooltip_text(self.tr("Activate", "Активувати"))
            activate.get_accessible().set_name(
                self.tr(f"Restore {title}", f"Відновити «{title}»") if window.hidden
                else self.tr(f"Focus {title}", f"Перейти до «{title}»"))
            self.overview_actions[window.id, "focus"] = activate
            activate.set_hexpand(True)
            actions.add(activate)
            # The design's card: title and window buttons, then the preview,
            # then where the window lives and how to place it.
            card.add(actions)
            buttons = actions
            if self.desktop.overview_preview and self.desktop.overview_preview.ready():
                well = mark(Gtk.DrawingArea(), "ml-overview-well")
                well.set_size_request(-1, 120)
                well.connect("size-allocate", self.queue_overview_preview)
                self.preview_wells[window.id] = well
                card.add(well)
            else:
                well = mark(Gtk.Box(), "ml-overview-well")
                well.set_size_request(-1, 96)
                glyph = app_icon(app, symbol, 24)
                glyph.set_halign(Gtk.Align.CENTER)
                glyph.set_valign(Gtk.Align.CENTER)
                well.set_center_widget(mark(glyph, "ml-chrome-glyph"))
                card.add(well)
            details = [window.output] if self.overview_all.get_active() else []
            if self.desktop.direct and window.workspace:
                details.append(self.tr(f"Workspace {window.workspace}", f"Робочий стіл {window.workspace}"))
            if window.hidden:
                details.append(self.tr("Minimized", "Згорнуто"))
            footer = Gtk.Box(spacing=5)
            footer.pack_start(mark(label(" · ".join(details), xalign=0, ellipsize=Pango.EllipsizeMode.END), "ml-muted"),
                              True, True, 0)
            destinations = [ws for ws in self.desktop.workspaces
                            if ws["output"] == window.output and ws["name"] != window.workspace]
            placement = Gtk.Box(spacing=5)
            if self.desktop.direct and destinations:
                placement.add(mark(self.workspace_picker(destinations,
                                   self.tr("Move to workspace", "Перенести на робочий стіл"), window),
                                   "ml-detail-control"))
            if len(self.desktop.bars) > 1:
                move = Gtk.MenuButton()
                move.add(icon("video-display-symbolic"))
                move.get_accessible().set_name(self.tr("Move to display", "Перенести на екран"))
                mark(move, "ml-button", "ml-detail-control")
                targets = Gtk.Menu()
                for target in self.desktop.bars:
                    if target != window.output:
                        menu_item = Gtk.MenuItem(label=target)
                        menu_item.connect("activate", lambda _, name=target, w=window: self.desktop.change_window(w, "move", name))
                        targets.append(menu_item)
                targets.show_all()
                move.set_popup(targets)
                placement.add(move)
            if not window.hidden:
                buttons.add(self.overview_action(window, "minimize", "Minimize", "Згорнути", "minimize"))
                if self.desktop.direct and not window.fullscreen:
                    if window.maximized:
                        buttons.add(self.overview_action(window, "maximize", "Restore size of", "Відновити розмір", "restore"))
                    else:
                        buttons.add(self.overview_action(window, "maximize", "Maximize", "Розгорнути", "maximize"))
            close = self.overview_action(window, "close", "Close", "Закрити", "close")
            buttons.add(mark(close, "ml-close"))
            if self.desktop.direct and self.desktop.direct.supports_snap and window.workspace_active and not window.hidden:
                placement.add(self.overview_action(window, "snap-left", "Snap left", "Прикріпити ліворуч", "snap-left"))
                placement.add(self.overview_action(window, "snap-right", "Snap right", "Прикріпити праворуч", "snap-right"))
                if window.snap:
                    placement.add(self.overview_action(window, "unsnap", "Restore floating size of", "Повернути вільний розмір", "unsnap"))
            footer.pack_end(placement, False, False, 0)
            if placement.get_children() or details:
                card.add(footer)
            self.context(activate, lambda w=window: [
                (widget.get_tooltip_text(), widget.clicked) for change in ("focus", "minimize", "maximize", "snap-left",
                 "snap-right", "unsnap", "close") if (widget := self.overview_actions.get((w.id, change))) is not None
            ])
            self.cards.add(card)
        if not windows:
            self.cards.add(label(self.tr("No open windows", "Немає відкритих вікон")))
        self.cards.show_all()
        self.size_overview()
        self.queue_overview_preview()
        if previous:
            target = self.overview_actions.get(previous) or self.overview_actions.get((previous[0], "focus"))
            (target or self.overview_all).grab_focus()

    def size_launcher(self):
        bounds = self.output["rect"]
        width = max(1, min(850, bounds["width"] - 24))
        reserved = 0 if self.fullscreen else self.top_reserve() + self.bottom_size[1]
        columns = max(1, (width - 46 + APPLICATION_GRID_GAP) // (APPLICATION_CARD_WIDTH + APPLICATION_GRID_GAP))
        count = len(self.launcher_grid.get_children())
        rows = (count + columns - 1) // columns
        preferred_height = 130 + min(2, rows) * (APPLICATION_CARD_HEIGHT + APPLICATION_GRID_GAP)
        if rows > 2:
            preferred_height += LAUNCHER_PAGE_DOTS_HEIGHT  # the page dots under a grid of more than one page
        height = max(1, min(preferred_height, bounds["height"] - reserved - 24))
        used_columns = max(1, min(columns, count))
        self.launcher_grid.set_max_children_per_line(used_columns)
        self.launcher_grid.set_size_request(
            used_columns * (APPLICATION_CARD_WIDTH + APPLICATION_GRID_GAP) - APPLICATION_GRID_GAP, -1)
        self.popup_body.set_size_request(width, height)

    def launcher_pages(self, scrolled):
        """Dots under the launcher's grid, one a page, when its applications fill more than one (render 07).

        A page is what the grid's view shows; the dot of the page in view is lit, and a dot scrolls to its page."""
        indicator = Gtk.Box(halign=Gtk.Align.CENTER, margin_top=8)
        indicator.set_no_show_all(True)
        dots = Gtk.Box(spacing=8)
        # A long list numbers its pages: a row of dozens of dots tells nothing and outgrows the popup.
        number = mark(label(xalign=.5), "ml-muted", "ml-page-number")
        indicator.pack_start(dots, False, False, 0)
        indicator.pack_start(number, False, False, 0)
        adjustment = scrolled.get_vadjustment()

        def page_count():
            view, total = adjustment.get_page_size(), adjustment.get_upper()
            return 1 if view < 1 else max(1, -(-int(total - 2) // int(view)))

        def turn(page):
            view = adjustment.get_page_size()
            adjustment.set_value(min(page * view, adjustment.get_upper() - view))

        def update(*_):
            count = page_count()
            view = adjustment.get_page_size()
            at_end = adjustment.get_value() + view >= adjustment.get_upper() - 2
            current = count - 1 if at_end else min(count - 1, int((adjustment.get_value() + view / 2) // max(1, view)))
            many = count > LAUNCHER_PAGE_DOTS_MAX
            number.set_visible(count > 1 and many)
            dots.set_visible(count > 1 and not many)
            indicator.set_visible(count > 1)
            if many:
                number.set_text(self.tr(f"Page {current + 1} of {count}", f"Сторінка {current + 1} з {count}",
                                        f"Seite {current + 1} von {count}"))
                return
            children = dots.get_children()
            if len(children) != count:
                for child in children:
                    child.destroy()
                for page in range(count):
                    dot = mark(Gtk.Button(can_focus=False, relief=Gtk.ReliefStyle.NONE), "ml-page-dot")
                    dot.set_size_request(8, 8)
                    dot.connect("clicked", lambda _button, target=page: turn(target))
                    dots.pack_start(dot, False, False, 0)
                children = dots.get_children()
            for page, dot in enumerate(children):
                context = dot.get_style_context()
                (context.add_class if page == current else context.remove_class)("ml-active")
                dot.get_accessible().set_name(self.tr(f"Page {page + 1} of {count}", f"Сторінка {page + 1} з {count}",
                                                      f"Seite {page + 1} von {count}"))
                dot.show()

        adjustment.connect("changed", update)
        adjustment.connect("value-changed", update)
        return indicator

    def launcher(self):
        mark(self.popup_body, "ml-launcher")
        title = self.tr("Applications", "Програми")
        self.popup.get_accessible().set_name(title)
        heading = Gtk.Box(spacing=10)
        heading.pack_start(mark(icon("stack", 22), "ml-chrome-glyph"), False, False, 0)
        heading.pack_start(mark(label(title, xalign=0), "ml-heading"), True, True, 0)
        close = mark(self.close_button(), "ml-launcher-control")
        close.set_size_request(40, 40)
        heading.pack_end(close, False, False, 0)
        self.popup_body.pack_start(heading, False, False, 0)
        toolbar = Gtk.Box(spacing=8)
        search = mark(Gtk.SearchEntry(), "ml-entry", "ml-launcher-control")
        search.set_size_request(-1, 40)
        search.get_accessible().set_name(self.tr("Search apps and actions", "Пошук програм і дій"))
        self.popup_focus = search
        search_overlay = Gtk.Overlay()
        search_overlay.add(search)
        placeholder = mark(label(self.tr("Search applications", "Пошук програм"), xalign=0, margin_start=34),
                           "ml-launcher-placeholder")
        placeholder.set_no_show_all(True)
        search_overlay.add_overlay(placeholder)
        search_overlay.set_overlay_pass_through(placeholder, True)
        search.connect("changed", lambda entry: placeholder.set_visible(not entry.get_text()))
        placeholder.show()
        toolbar.pack_start(search_overlay, True, True, 0)
        reload_button = mark(button(self.tr("Refresh applications", "Оновити програми"),
                                    self.desktop.reload_apps, "refresh"), "ml-launcher-control", "ml-chrome-tile",
                             "ml-lavender")
        reload_button.set_size_request(40, 40)
        toolbar.pack_end(reload_button, False, False, 0)
        self.popup_body.pack_start(toolbar, False, False, 0)
        scrolled = mark(Gtk.ScrolledWindow(), "ml-scroll")
        scrolled.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        scrolled.set_kinetic_scrolling(True)
        results = mark(Gtk.FlowBox(selection_mode=Gtk.SelectionMode.SINGLE, activate_on_single_click=True,
                                   column_spacing=APPLICATION_GRID_GAP, row_spacing=APPLICATION_GRID_GAP,
                                   min_children_per_line=1, halign=Gtk.Align.CENTER, valign=Gtk.Align.START),
                       "ml-launcher-grid")
        results.get_accessible().set_name(self.tr("Application results", "Результати пошуку програм"))
        results.set_focus_vadjustment(scrolled.get_vadjustment())
        self.launcher_grid = results
        self.size_launcher()
        scrolled.add(results)
        self.popup_body.pack_start(scrolled, True, True, 0)
        self.popup_body.pack_start(self.launcher_pages(scrolled), False, False, 0)
        feedback = mark(label(wrap=True, xalign=0), "ml-muted")
        feedback.set_no_show_all(True)
        self.popup_body.pack_start(feedback, False, False, 0)
        shell_actions = ("panel-editor", "bindings", "window-actions")
        shown = None

        def focused_window(windows):
            return next((window for window in windows if window.focused and window.output == self.name
                         and window.workspace_active and not window.hidden), None)

        def launch(item):
            if item is not None:
                if item.app_key in ("panel-editor", "bindings"):
                    self.open("editor" if item.app_key == "panel-editor" else "bindings")
                elif item.app_key == "window-actions":
                    try:
                        _, _, windows, _ = self.desktop.direct.snapshot()
                    except UI_ERRORS as error:
                        print(f"mainline-shell: desktop window actions: {error}", file=sys.stderr)
                        return
                    window = focused_window(windows)
                    if not window or window.id != item.window_id:
                        search_apps(windows=windows)
                        return
                    x, y, _, _ = window.rect
                    self.open("window-menu", menu=(window, x + 8, y + 4))
                else:
                    try:
                        self.desktop.launch(self, item.app_key)
                    except UI_ERRORS as error:
                        print(f"mainline-shell: launch application: {error}", file=sys.stderr)
                        feedback.set_text(self.tr("Could not open this application.", "Не вдалося відкрити цю програму."))
                        feedback.show()

        def search_apps(*, windows=None, force=False):
            nonlocal shown
            query = search.get_text()
            terms = search_text(query).split()
            window = focused_window(self.desktop.windows if windows is None else windows) if self.desktop.direct else None
            signature = query, (window.id, window.title) if window else None
            if not force and signature == shown:
                return
            previous = results.get_selected_children()
            was_focused = bool(previous and previous[0].is_focus())
            previous_key = previous[0].app_key if previous and shown and query == shown[0] else None
            shown = signature
            replace_contents(results)
            extras = [*BUILTINS, *shell_actions]
            matches = []
            for key in extras + list(self.desktop.apps):
                if key == "panel-editor":
                    name, symbol, app = self.tr("Configure panel", "Налаштувати панель"), "sliders", None
                    aliases = "панель dock topbar налаштування"
                elif key == "bindings":
                    name, symbol, app = self.tr("Keyboard shortcuts", "Клавіатурні скорочення"), "preferences-desktop-keyboard-shortcuts-symbolic", None
                    aliases = "bindings sway i3 клавіші комбінації"
                elif key == "window-actions":
                    if not window:
                        continue
                    name = self.tr(f"Window actions for {window.title}", f"Дії з вікном «{window.title}»")
                    symbol, app = "preferences-system-windows-symbolic", None
                    aliases = "window actions window menu minimize maximize restore close дії з вікном згорнути розгорнути відновити закрити"
                else:
                    name, symbol, app = self.desktop.app_details(key)
                    aliases = " ".join(BUILTINS[key][:2]) if key in BUILTINS else (app.get_description() or "")
                    if app and hasattr(app, "get_keywords"):
                        aliases += " " + " ".join(app.get_keywords() or [])
                haystack = search_text(" ".join((key, name, aliases)))
                if all(word in haystack for word in terms):
                    priority = ((0, extras.index(key)) if key in BUILTINS else
                                (2 if not terms and key in shell_actions else 1, search_text(name)))
                    matches.append((priority, key, name, symbol, app))
            selected = None
            for _, key, name, symbol, app in sorted(matches):
                tint_index = crc32(key.encode("utf-8")) % len(APPLICATION_TINT_ORDER)
                tint = APPLICATION_TINTS.get(key, APPLICATION_TINT_ORDER[tint_index])
                item = mark(Gtk.FlowBoxChild(can_focus=True), "ml-button", "ml-chrome-tile", "ml-launcher-card", f"ml-{tint}")
                item.set_size_request(APPLICATION_CARD_WIDTH, APPLICATION_CARD_HEIGHT)
                item.app_key = key
                item.get_accessible().set_name(name)
                if key == "window-actions":
                    item.window_id = window.id
                contents = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, valign=Gtk.Align.CENTER, spacing=10)
                contents.pack_start(app_icon(app, symbol, 32), False, False, 0)
                contents.pack_start(label(name, justify=Gtk.Justification.CENTER, wrap=True,
                                          wrap_mode=Pango.WrapMode.WORD_CHAR, lines=2,
                                          ellipsize=Pango.EllipsizeMode.END, max_width_chars=14), False, False, 0)
                item.add(contents)
                results.add(item)
                if key == previous_key:
                    selected = item
                if key not in shell_actions:
                    self.context(item, lambda target=key: [(self.tr("Pin to dock", "Закріпити в доці"),
                                                           lambda: self.pin_entry(target, True))])
            results.show_all()
            selected = selected or results.get_child_at_index(0)
            if selected:
                results.select_child(selected)
            if was_focused:
                (selected or search).grab_focus()
            if self.desktop.apps_error:
                feedback.set_text(self.tr("Could not load installed applications. Use Refresh to try again.",
                                          "Не вдалося завантажити встановлені програми. Спробуйте оновити список."))
            else:
                feedback.set_text(self.tr("No matching applications or actions", "Немає відповідних програм або дій"))
            feedback.set_visible(self.desktop.apps_error or not matches)
            self.size_launcher()
            self.popup.resize(1, 1)

        def selected_result():
            return next(iter(results.get_selected_children()), None)

        def search_activation(_entry):
            # Gtk.SearchEntry debounces search-changed, so Enter can arrive first.
            search_apps()
            launch(selected_result())

        def move_focus(_entry, event):
            if event.keyval == Gdk.KEY_Down:
                search_apps()
                if selected := selected_result():
                    selected.grab_focus()
                    return True
            return False

        self.refresh_launcher = search_apps
        search.connect("search-changed", lambda _: search_apps())
        search.connect("activate", search_activation)
        search.connect("key-press-event", move_focus)
        results.connect("child-activated", lambda _, child: launch(child))
        search_apps()

    def send_notice(self, command=None):
        address = os.environ.get("MAINLINE_SHELL_NOTIFICATIONS_SOCKET")
        if not address:
            return {}
        try:
            with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as peer:
                peer.settimeout(.22)
                peer.connect(address)
                state = json.loads(peer.recv(65536))
                if command:
                    peer.sendall(command.encode("ascii"))
                    # Read the acknowledgement/state when the operation publishes it.
                    if command.startswith("dnd "):
                        state = json.loads(peer.recv(65536))
                return state
        except UI_ERRORS:
            return {}

    def notifications(self):
        mark(self.popup_body, "ml-notices")
        self.popup_body.set_size_request(min(430, self.output["rect"]["width"] - 20), -1)
        self.popup_focus = mark(button(self.tr("Controls", "Керування"), lambda: self.open("quick"), "sliders"),
                                "ml-detail-control")
        heading = self.heading(self.tr("Notifications", "Сповіщення"), self.popup_focus)
        mark(heading, "ml-detail-heading")
        glyph = mark(icon("notifications", 22), "ml-chrome-glyph")
        heading.pack_start(glyph, False, False, 0)
        heading.reorder_child(glyph, 0)
        mark(heading.get_children()[-1], "ml-detail-control")
        for control in (self.popup_focus, heading.get_children()[-1]):
            control.set_valign(Gtk.Align.CENTER)
        controls = Gtk.Box(spacing=8)
        quiet = mark(Gtk.Box(spacing=6), "ml-notice-card", "ml-chrome-tile", "ml-sky")
        quiet.add(mark(icon("moon", 22), "ml-chrome-glyph"))
        dnd_name = self.tr("Do not disturb", "Не турбувати")
        quiet.pack_start(label(dnd_name, xalign=0, wrap=True, lines=2,
                               ellipsize=Pango.EllipsizeMode.END), True, True, 0)
        self.notice_dnd = Gtk.Switch(sensitive=False, valign=Gtk.Align.CENTER)
        self.notice_dnd.get_accessible().set_name(dnd_name)

        def do_not_disturb(_widget, enabled):
            self.notice_request(f"dnd {int(enabled)}")
            return True

        self.notice_dnd_signal = self.notice_dnd.connect("state-set", do_not_disturb)
        quiet.pack_end(self.notice_dnd, False, False, 0)
        controls.pack_start(quiet, True, True, 0)
        self.notice_clear = mark(button(self.tr("Clear history", "Очистити історію"),
                                        lambda: self.notice_request("clear")),
                                 "ml-detail-control", "ml-chrome-tile", "ml-apricot")
        self.notice_clear.set_sensitive(False)
        controls.pack_end(self.notice_clear, False, False, 0)
        self.popup_body.add(controls)
        scrolled = mark(Gtk.ScrolledWindow(), "ml-scroll")
        scrolled.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        scrolled.set_max_content_height(420)
        scrolled.set_propagate_natural_height(True)
        self.notice_scroller = scrolled
        self.notification_list = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8, margin_start=2,
                                         margin_end=2, margin_bottom=4)
        scrolled.add(self.notification_list)
        self.popup_body.add(scrolled)
        self.notice_navigation = Gtk.Box(spacing=8, halign=Gtk.Align.CENTER)
        self.notice_navigation.set_no_show_all(True)
        self.popup_body.add(self.notice_navigation)
        self.notice_view = ()
        address = os.environ.get("MAINLINE_SHELL_NOTIFICATIONS_SOCKET")
        if not address:
            self.show_notices(None)
            return
        peer = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        peer.setblocking(False)
        try:
            peer.connect(address)
        except OSError:
            peer.close()
            self.show_notices(None)
            return
        self.notice_peer = peer
        self.notice_watch = GLib.io_add_watch(peer.fileno(), GLib.PRIORITY_DEFAULT,
                                             GLib.IO_IN | GLib.IO_HUP | GLib.IO_ERR, self.read_notices)

    def close_notices(self):
        if self.notice_watch:
            GLib.source_remove(self.notice_watch)
            self.notice_watch = 0
        if self.notice_peer:
            self.notice_peer.close()
            self.notice_peer = None

    def read_notices(self, _fd, _condition):
        try:
            data = self.notice_peer.recv(65536)
            if data:
                self.show_notices(json.loads(data))
                return GLib.SOURCE_CONTINUE
        except BlockingIOError:
            return GLib.SOURCE_CONTINUE
        except (OSError, ValueError):
            pass
        self.notice_watch = 0  # GLib removes the current source on return.
        self.close_notices()
        self.show_notices(None)
        return GLib.SOURCE_REMOVE

    def notice_request(self, command):
        if self.notice_peer is None:
            return
        try:
            self.notice_peer.send(command.encode("ascii"))
        except OSError:
            self.close_notices()
            self.show_notices(None)

    def show_notices(self, state):
        self.notice_dnd.set_sensitive(state is not None)
        self.notice_clear.set_sensitive(bool(state and state["total"]))
        if state:
            with self.notice_dnd.handler_block(self.notice_dnd_signal):
                self.notice_dnd.set_active(state["dnd"])
        rows = state["rows"] if state else []
        page = state["page"] if state else 0
        older = state.get("older", False) if state else False
        view = (rows, page, older) if state else None
        if view == self.notice_view:
            return
        scroll = self.notice_scroller.get_vadjustment()
        old_scroll = scroll.get_value() if self.notice_view and page == self.notice_view[1] else 0
        self.notice_view = view
        focus = getattr(self.popup.get_focus(), "notice_target", None)
        targets = {}

        def action(container, key, title, command, symbol=None):
            widget = mark(button(title, lambda: self.notice_request(command), symbol), "ml-detail-control")
            widget.notice_target = key
            targets[key] = widget
            container.add(widget)
            return widget

        replace_contents(self.notification_list)
        replace_contents(self.notice_navigation)
        if state is None:
            self.notification_list.add(label(self.tr("Notifications are unavailable", "Сповіщення недоступні"), xalign=0))
        elif not rows:
            self.notification_list.add(label(self.tr("No notifications", "Немає сповіщень"), xalign=0))
        for index, notice in enumerate(rows):
            card = mark(Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6), "ml-notice-card", "ml-chrome-tile",
                        "ml-lavender" if index % 2 == 0 else "ml-mint")
            line = Gtk.Box(spacing=6)
            line.pack_start(mark(icon("notifications", 22), "ml-chrome-glyph"), False, False, 0)
            line.pack_start(label(notice["app"], xalign=0, ellipsize=Pango.EllipsizeMode.END), True, True, 0)
            line.pack_start(mark(label(notice["time"], ellipsize=Pango.EllipsizeMode.END, max_width_chars=16), "ml-muted"),
                            False, False, 0)
            action(line, (notice["id"], "remove"), self.tr("Dismiss notification", "Прибрати сповіщення"),
                   f'remove {notice["id"]}', "close")
            card.add(line)
            card.add(mark(label(notice["summary"], xalign=0, wrap=True), "ml-heading"))
            if notice.get("body"):
                card.add(mark(label(notice["body"], xalign=0, wrap=True, max_width_chars=42), "ml-muted"))
            actions = Gtk.FlowBox(selection_mode=Gtk.SelectionMode.NONE, row_spacing=6, column_spacing=6,
                                  halign=Gtk.Align.END)
            for index, (_, title) in enumerate(notice.get("actions", [])):
                key = notice["id"], notice["revision"], index
                control = action(actions, key, title, f"action {key[0]} {index} {key[1]}")
                control.set_size_request(128, -1)
                control.set_halign(Gtk.Align.END)
                control.get_child().set_ellipsize(Pango.EllipsizeMode.END)
                control.get_child().set_max_width_chars(19)
                mark(control, "ml-chrome-tile", "ml-aqua")
            if actions.get_children():
                card.add(actions)
            self.notification_list.add(card)
        if page:
            action(self.notice_navigation, "newer", self.tr("Newer", "Новіші"), f"page {page - 1}")
        if older:
            action(self.notice_navigation, "older", self.tr("Older", "Старіші"), f"page {page + 1}")
        self.notice_navigation.set_visible(bool(page or older))
        for control in self.notice_navigation.get_children():
            control.show_all()
        self.notification_list.show_all()
        rect = self.output["rect"]
        width = min(430, rect["width"] - 20)
        _, height = self.notification_list.get_preferred_height_for_width(max(1, width - 24))
        chrome = 136 if page or older else 88
        limit = min(420, max(1, rect["height"] - self.top_reserve() - self.bottom_size[1] - chrome))
        self.notice_scroller.set_min_content_height(min(height, limit))
        if self.popup.get_mapped():
            natural = self.popup_body.get_preferred_size()[1]
            self.popup.resize(max(1, natural.width), max(1, natural.height))
        if focus is not None:
            targets.get(focus, self.popup_focus).grab_focus()

        def restore_scroll():
            if self.popup_kind == "notifications" and self.notice_view is view:
                scroll.set_value(old_scroll)
            return GLib.SOURCE_REMOVE

        GLib.idle_add(restore_scroll)

    def quick_settings(self):
        mark(self.popup_body, "ml-quick")
        self.popup_body.set_size_request(min(427, self.output["rect"]["width"] - 20), -1)
        actions = Gtk.Box(spacing=6)
        # The same power sheet as the panel button: lock, suspend, log out,
        # restart and power off, with confirmation for the session actions.
        actions.add(mark(button(self.tr("Power", "Живлення"), lambda: self.open("power", back=True), "power"),
                         "ml-quick-header", "ml-detail-control"))
        actions.add(mark(button(self.tr("Settings", "Налаштування"),
                                lambda: self.desktop.launch(self, "settings"), "sliders"),
                         "ml-quick-header", "ml-detail-control"))
        header = self.heading(self.tr("Quick settings", "Швидкі налаштування"), actions)
        mark(header.get_children()[-1], "ml-quick-header", "ml-detail-control")
        self.quick_error = mark(label(wrap=True, xalign=0, max_width_chars=42), "ml-muted")
        self.quick_error.set_no_show_all(True)
        self.quick_error.connect("notify::label", lambda error, _: error.set_visible(bool(error.get_text())))
        self.quick_body = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
        self.quick_scroller = mark(Gtk.ScrolledWindow(), "ml-scroll")
        self.quick_scroller.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        self.quick_scroller.add(self.quick_body)
        self.popup_body.add(self.quick_scroller)
        self.popup_body.add(self.quick_error)
        self.render_controls()

    def quick_updates_tile(self):
        """Mainline Shell updates, moved from the dock. Opens the check/install sheet."""
        title = self.tr("Updates", "Оновлення", "Updates")
        tile = mark(Gtk.Button(), "ml-button", "ml-chrome-tile", "ml-aqua", "ml-quick-updates")
        tile.get_accessible().set_name(title)
        contents = Gtk.Box(spacing=8)
        contents.pack_start(mark(icon("refresh", 20), "ml-chrome-glyph"), False, False, 0)
        words = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, valign=Gtk.Align.CENTER)
        words.add(label(title, xalign=0))
        state = self.desktop.update_state.get("state")
        busy = self.desktop.update_busy
        detail = (self.tr("Checking…", "Перевірка…", "Wird geprüft…") if busy == "check" else
                  self.tr("Installing…", "Встановлення…", "Wird installiert…") if busy == "install" else
                  self.tr("Update available", "Доступне оновлення", "Update verfügbar") if state == "available" else
                  self.tr("Up to date", "Оновлено", "Aktuell") if state == "current" else
                  self.tr("Sign out to finish", "Вийдіть, щоб завершити", "Zum Abschließen abmelden") if state == "pending" else
                  self.tr("Check for updates", "Перевірити оновлення", "Nach Updates suchen"))
        words.add(mark(label(detail, xalign=0, ellipsize=Pango.EllipsizeMode.END), "ml-muted"))
        contents.pack_start(words, True, True, 0)
        contents.pack_end(mark(icon("chevron", 19), "ml-chrome-glyph"), False, False, 0)
        tile.add(contents)
        tile.connect("clicked", lambda _: self.open("updates", back=True))
        return tile

    def size_quick(self):
        rect = self.output["rect"]
        remaining = rect["height"] - self.top_reserve() - self.bottom_size[1]
        width = min(427, rect["width"] - 20)
        _, content = self.quick_body.get_preferred_height_for_width(max(1, width - 26))
        self.quick_scroller.set_min_content_height(min(content, max(48, remaining - 76)))
        if self.popup.get_mapped():
            natural = self.popup_body.get_preferred_size()[1]
            self.popup.resize(max(1, natural.width), max(1, natural.height))

    def render_controls(self):
        replace_contents(self.quick_body)
        values = self.desktop.device
        self.quick_radios = {}
        self.quick_sliders = {}
        if wifi := values.get("wifi"):
            self.radio_row("Wi-Fi", "wifi", "sky", wifi["enabled"], wifi["hardware"], [])
        if bt := values.get("bluetooth"):
            self.radio_row("Bluetooth", "bluetooth", "mint", bt["powered"], True, [bt["path"]])
        tools = Gtk.Box(spacing=8, homogeneous=True)
        dnd = self.send_notice().get("dnd", False)

        def change_dnd():
            result = self.send_notice(f"dnd {0 if dnd else 1}")
            if result:
                self.render_controls()
            else:
                self.quick_error.set_text(self.tr("Notifications are unavailable", "Сповіщення недоступні"))

        dnd_button = mark(button(self.tr("Do not disturb", "Не турбувати"), change_dnd, "moon", show_label=True),
                          "ml-chrome-tile", "ml-lavender")
        if dnd:
            mark(dnd_button, "ml-active")
        tools.add(dnd_button)
        tools.add(mark(button(self.tr("Displays", "Дисплеї"), lambda: self.open("editor"), "monitor", show_label=True),
                       "ml-chrome-tile", "ml-apricot"))
        self.quick_body.add(tools)
        if light := values.get("light"):
            self.control_slider(self.tr("Brightness", "Яскравість"), light["percent"], 1,
                                "brightness", "brightness", "aqua", [light["device"]])
        if sound := values.get("sound"):
            self.control_slider(self.tr("Volume", "Гучність"), sound["percent"], 0,
                                "volume", "speaker", "rose", [])
        self.quick_media = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        self.quick_media.set_no_show_all(True)
        self.quick_media_view = ()
        self.quick_body.add(self.quick_media)
        notices = mark(button(self.tr("Notifications", "Сповіщення"),
                              lambda: self.open("notifications"), "notifications", show_label=True),
                       "ml-chrome-tile", "ml-lavender")
        notices.get_child().pack_end(mark(icon("chevron", 19), "ml-chrome-glyph"), False, False, 0)
        self.quick_body.add(notices)
        if self.desktop.direct:
            self.quick_body.add(self.quick_updates_tile())
        self.quick_body.show_all()
        self.refresh_quick()
        self.size_quick()

    def radio_row(self, name, service, tint, enabled, sensitive, target):
        line = mark(Gtk.Box(spacing=10), "ml-chrome-tile", "ml-radio-tile", "ml-" + tint)
        details = mark(button(name, lambda: self.open(service)), "ml-details-link")
        details.remove(details.get_child())
        contents = Gtk.Box(spacing=8)
        contents.pack_start(mark(icon(service, 22), "ml-chrome-glyph"), False, False, 0)
        words = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, valign=Gtk.Align.CENTER)
        words.add(label(name, xalign=0, ellipsize=Pango.EllipsizeMode.END))
        status = mark(label(xalign=0, ellipsize=Pango.EllipsizeMode.END), "ml-muted")
        words.add(status)
        contents.pack_start(words, True, True, 0)
        contents.pack_end(mark(icon("chevron", 17), "ml-chrome-glyph"), False, False, 0)
        details.add(contents)
        line.pack_start(details, True, True, 0)
        switch = Gtk.Switch(active=enabled, sensitive=sensitive, valign=Gtk.Align.CENTER)
        switch.get_accessible().set_name(name)
        signal = switch.connect("state-set", lambda _, active:
                                self.send_control([service, "on" if active else "off", *target]))
        self.quick_radios[service] = status, switch, signal, target
        line.pack_end(switch, False, False, 0)
        self.quick_body.add(line)

    def control_slider(self, title, value, minimum, key, glyph, tint, target):
        row = mark(Gtk.Box(spacing=10), "ml-chrome-tile", "ml-" + tint)
        if key == "volume":
            details = mark(button(self.tr("Audio", "Звук"), lambda: self.open("audio"), glyph),
                           "ml-details-link", "ml-chrome-glyph")
            row.pack_start(details, False, False, 0)
        else:
            row.pack_start(mark(icon(glyph, 22), "ml-chrome-glyph"), False, False, 0)
        number = label(f"{value}%", width_chars=4)
        scale = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, minimum, 100, 1)
        scale.set_value(value)
        scale.set_draw_value(False)
        scale.set_tooltip_text(title)
        scale.get_accessible().set_name(title)

        def publish(widget):
            if getattr(widget, "queued", 0):
                GLib.source_remove(widget.queued)
            amount = str(round(widget.get_value()))
            number.set_text(amount + "%")

            def send():
                widget.queued = 0
                self.send_control([key, amount, *target])
                return GLib.SOURCE_REMOVE

            widget.queued = GLib.timeout_add(120, send)

        signal = scale.connect("value-changed", publish)
        self.quick_sliders[key] = number, scale, signal, target
        row.pack_start(scale, True, True, 0)
        row.pack_end(number, False, False, 0)
        self.quick_body.add(row)

    def send_control(self, words):
        self.desktop.change_control(words, lambda error: self.quick_error.set_text(error) if self.popup_kind == "quick" else None)
        return False

    def refresh_quick(self):
        values = self.desktop.device
        wifi, bt = values.get("wifi"), values.get("bluetooth")
        light, sound = values.get("light"), values.get("sound")
        radios = {key for key, state in (("wifi", wifi), ("bluetooth", bt)) if state}
        sliders = {key for key, state in (("brightness", light), ("volume", sound)) if state}
        if (radios != self.quick_radios.keys() or sliders != self.quick_sliders.keys()
                or (bt and self.quick_radios["bluetooth"][-1] != [bt["path"]])
                or (light and self.quick_sliders["brightness"][-1] != [light["device"]])):
            self.render_controls()
            return
        for key, enabled, sensitive, detail in (
                ("wifi", wifi and wifi["enabled"], wifi and wifi["hardware"], wifi and wifi.get("ssid")),
                ("bluetooth", bt and bt["powered"], bool(bt), bt and ", ".join(item["name"] for item in bt["devices"]))):
            if key not in self.quick_radios:
                continue
            status, switch, signal, _ = self.quick_radios[key]
            status.set_text(detail or (self.tr("Unavailable", "Недоступно") if not sensitive
                                       else self.tr("On", "Увімкнено") if enabled else self.tr("Off", "Вимкнено")))
            if switch.get_active() != enabled or switch.get_sensitive() != sensitive:
                with switch.handler_block(signal):
                    switch.set_sensitive(sensitive)
                    switch.set_active(enabled)
        for key, source in (("brightness", light), ("volume", sound)):
            if source and key in self.quick_sliders:
                number, scale, signal, _ = self.quick_sliders[key]
                if not scale.has_focus() and not getattr(scale, "queued", 0):
                    with scale.handler_block(signal):
                        scale.set_value(source["percent"])
                    number.set_text(f'{source["percent"]}%')
        if self.refresh_quick_media(values.get("media")):
            self.size_quick()

    def refresh_quick_media(self, media):
        fields = ("token", "title", "subtitle", "previous", "next", "playing", "play", "pause")
        view = tuple(media.get(field) for field in fields) if media and media.get("title") else ()
        if self.quick_media_view == view:
            return False
        self.quick_media_view = view
        replace_contents(self.quick_media)
        self.quick_media.set_visible(bool(view))
        if not view:
            return True
        token, title, subtitle, previous, following, playing, can_play, can_pause = view
        line = mark(Gtk.Box(spacing=8), "ml-chrome-tile", "ml-aqua", "ml-media-tile")
        line.pack_start(mark(icon("audio-x-generic-symbolic", 24), "ml-chrome-glyph"), False, False, 0)
        info = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, valign=Gtk.Align.CENTER)
        info.add(label(title, xalign=0, ellipsize=Pango.EllipsizeMode.END))
        if subtitle:
            info.add(mark(label(subtitle, xalign=0, ellipsize=Pango.EllipsizeMode.END), "ml-muted"))
        line.pack_start(info, True, True, 0)
        transport = Gtk.Box(spacing=3, valign=Gtk.Align.CENTER)
        for action, en, uk, available in (
                ("previous", "Previous track", "Попередній трек", previous),
                ("pause" if playing else "play", "Pause" if playing else "Play", "Пауза" if playing else "Пуск",
                 can_pause if playing else can_play),
                ("next", "Next track", "Наступний трек", following)):
            item = button(self.tr(en, uk), lambda command=action: self.send_control(["media", command, token]), action)
            item.set_sensitive(bool(available))
            transport.add(item)
        line.pack_end(transport, False, False, 0)
        self.quick_media.add(line)
        line.show_all()
        return True

    def editor(self):
        mark(self.popup_body, "ml-editor")
        rect = self.output["rect"]
        self.popup_body.set_size_request(min(760, rect["width"] - 24), -1)
        title = self.tr("Configure panel", "Налаштувати панель")
        self.popup.get_accessible().set_name(title)
        shortcuts = mark(button(self.tr("Keyboard shortcuts", "Клавіатурні скорочення"), lambda: self.open("bindings"),
                                "keyboard"), "ml-detail-control", "ml-header-action")
        if hint := self.desktop.shortcuts.get("bindings"):
            shortcuts.set_tooltip_text(f"{shortcuts.get_tooltip_text()} ({hint})")
        self.sheet_heading(title, "panel", shortcuts)
        self.edit_original = deepcopy(self.profile)
        self.edit_next = deepcopy(self.profile)
        self.edit_saved = deepcopy(self.desktop.profiles.data)
        scrolled = mark(Gtk.ScrolledWindow(), "ml-scroll")
        scrolled.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        scrolled.set_propagate_natural_height(True)
        # A layer-shell popup has no outer window to scroll. Keep the footer
        # visible and scroll the rows inside the work area.
        # Header, footer, message and the margins around the popup.
        reserved = (16 if self.fullscreen else self.top_reserve() + (self.bottom_size or (0, 0))[1] + 24) + 190
        limit = max(160, rect["height"] - reserved)
        scrolled.set_max_content_height(limit)
        column = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10, margin_start=4, margin_end=8,
                         margin_top=2, margin_bottom=6)
        scrolled.add(column)
        self.popup_body.pack_start(scrolled, True, True, 0)
        self.rotation_controls(column)
        self.popup_focus = self.edit_grid(column)
        column.show_all()
        _, content = column.get_preferred_height_for_width(max(1, min(760, rect["width"] - 24) - 40))
        scrolled.set_min_content_height(min(content, limit))
        commands = Gtk.Box(spacing=8, margin_top=2)
        for text, action, primary in (
                (self.tr("Apply", "Застосувати"), self.apply_editor, True),
                (self.tr("Undo", "Скасувати останню зміну"), self.undo_editor, False),
                (self.tr("Reset", "Скинути"), self.reset_editor, False)):
            control = mark(button(text, action), "ml-detail-control")
            if primary:
                mark(control, "ml-primary")
                control.set_size_request(132, -1)
            commands.add(control)
        commands.pack_end(mark(button(self.tr("Save display layout", "Зберегти розміщення моніторів"), self.save_layout),
                               "ml-detail-control"), False, False, 0)
        self.popup_body.add(commands)
        self.edit_message = mark(label(xalign=0, wrap=True, max_width_chars=60), "ml-muted")
        self.popup_body.add(self.edit_message)
        self.edit_preview_hint()

    def edit_preview_hint(self):
        if self.popup_kind != "editor" or not hasattr(self, "edit_message"):
            return
        if panel_profile(self.edit_next) != panel_profile(self.desktop.profiles.panel(self.identity)):
            self.edit_message.set_text(self.tr("The panel shows a preview. Apply keeps it; closing restores the saved panel.",
                                               "Панель показує попередній перегляд. «Застосувати» зберігає зміни, "
                                               "закриття повертає збережену панель."))

    def rotation_controls(self, column):
        rect = self.output["rect"]
        current = Gtk.Box(spacing=10)
        current.pack_start(mark(label(self.tr("Current display", "Поточний екран"), xalign=0), "ml-editor-section"),
                           False, False, 0)
        model = self.output.get("model")
        mode = self.output.get("current_mode") or {}
        size = (f"{mode['width']} × {mode['height']}" if mode.get("width") and mode.get("height")
                else f"{rect['width']} × {rect['height']}")
        current.pack_start(mark(label(f"{model} · {self.name} ({size})" if model else f"{self.name} ({size})",
                                      xalign=0, ellipsize=Pango.EllipsizeMode.END), "ml-muted"), True, True, 0)
        self.edit_all = Gtk.CheckButton(label=self.tr("Apply to all displays", "Застосувати до всіх екранів"))
        current.pack_end(self.edit_all, False, False, 0)
        column.add(current)
        title = self.tr("Display rotation", "Поворот екрана")
        row = Gtk.Box(spacing=8)
        row.pack_start(label(title, xalign=0, width_chars=14), False, False, 0)
        self.rotation_display = Gtk.ComboBoxText()
        self.rotation_display.get_accessible().set_name(self.tr("Display", "Екран"))
        row.pack_start(self.rotation_display, True, True, 0)
        self.rotation = Gtk.ComboBoxText()
        for token, en, uk in (("normal", "Normal", "Без повороту"), ("90", "90°", "90°"),
                              ("180", "180°", "180°"), ("270", "270°", "270°")):
            self.rotation.append(token, self.tr(en, uk))
        self.rotation.get_accessible().set_name(title)
        self.rotation_rows = ()
        self.rotation_current = None
        self.rotation_handler = self.rotation_display.connect("changed", self.update_rotation_choice)
        self.refresh_rotation_displays()
        row.add(self.rotation)
        row.add(mark(button(self.tr("Apply rotation", "Застосувати поворот"), self.apply_rotation), "ml-detail-control"))
        column.add(row)

    def refresh_rotation_displays(self):
        displays = {output["name"]: output.get("model") for output in self.desktop.outputs
                    if output.get("active") and OUTPUT_NAME.fullmatch(output["name"])}
        rows = tuple(displays.items())
        if rows != self.rotation_rows:
            selected = self.rotation_display.get_active_id()
            with self.rotation_display.handler_block(self.rotation_handler):
                self.rotation_display.remove_all()
                for name, model in rows:
                    self.rotation_display.append(name, f"{model} · {name}" if model else name)
                self.rotation_display.set_active_id(selected if selected in displays else self.name)
            self.rotation_rows = rows
        self.update_rotation_choice()

    def update_rotation_choice(self, *_):
        display = self.rotation_display.get_active_id()
        output = next((item for item in self.desktop.outputs if item["name"] == display and item.get("active")), None)
        current = (display, output["transform"], output.get("make"), output.get("model"),
                   output.get("serial")) if output else None
        if current == self.rotation_current:
            return
        self.rotation_current = current
        if not current or not self.rotation.set_active_id(output["transform"]):
            self.rotation.set_active(-1)

    def apply_rotation(self):
        transform = self.rotation.get_active_id()
        display = self.rotation_display.get_active_id()
        if transform not in ("normal", "90", "180", "270") or not display or not OUTPUT_NAME.fullmatch(display):
            return

        def apply(value):
            if self.desktop.direct:
                self.desktop.direct.apply_display_profiles({display: {"transform": value}})
            else:
                self.desktop.sway.command(f"output {display} transform {value}")

        try:
            outputs = self.desktop.direct.snapshot()[0] if self.desktop.direct else self.desktop.sway.request("get_outputs")
            output = next((item for item in outputs if item["name"] == display and item["active"]), None)
            if output is None:
                self.edit_message.set_text(self.tr("Display is disconnected", "Екран від’єднано"))
                return
            original = output["transform"]
            if transform == original:
                return
            apply(transform)
            try:
                self.desktop.profiles.save_rotation(output, self.desktop.profiles.keys(outputs)[display], transform)
            except UI_ERRORS:
                apply(original)
                raise
            self.edit_message.set_text(self.tr("Display rotation saved", "Поворот екрана збережено"))
            self.desktop.queue_refresh()
        except UI_ERRORS as error:
            self.edit_message.set_text(str(error))

    def edit_grid(self, column):
        self.edit_options = Gtk.Grid(row_spacing=8, column_spacing=12, column_homogeneous=False)
        column.add(self.edit_options)
        self.edit_widgets = {}
        cells = []
        for key, (low, high) in PANEL_NUMBERS.items():
            digits = dict(zip(PANEL_NUMBERS, DIGITS))[key]
            control = Gtk.SpinButton.new_with_range(low, high, 1 if not digits else .1)
            control.set_digits(digits)
            control.set_value(self.edit_next[key])
            control.set_width_chars(5)
            control.get_accessible().set_name(self.tr(*PANEL_KEYS[key]))
            control.connect("value-changed", lambda w, field=key: self.edit_value(field, w.get_value()))
            self.edit_widgets[key] = control
            cells.append((self.tr(*PANEL_KEYS[key]), control))
        for key, title, indexes in (
                ("density", self.tr("Density", "Щільність"), (("compact", "Compact", "Компактна"), ("regular", "Regular", "Звичайна"), ("large", "Large", "Велика"))),
                ("dock_mode", self.tr("Bottom dock", "Нижня панель"),
                 (("always", "Always visible outside fullscreen", "Завжди видима поза повноекранним режимом"),
                  ("gesture", "Show on gesture or click", "Показувати жестом або натисканням"))),
                ("time", self.tr("Clock", "Годинник"), (("24h-date", "24h with date", "24 год із датою"), ("24h", "24h", "24 год"),
                                                       ("12h-date", "12h with date", "12 год із датою"), ("12h", "12h", "12 год")))):
            choice = Gtk.ComboBoxText()
            for token, en, uk in indexes:
                choice.append(token, self.tr(en, uk))
            choice.set_active_id(self.edit_next[key])
            choice.get_accessible().set_name(title)
            choice.connect("changed", lambda w, field=key: self.edit_value(field, w.get_active_id()))
            self.edit_widgets[key] = choice
            cells.append((title, choice))
        # Two columns at desktop width, one on a narrow portrait output.
        columns = 2 if self.output["rect"]["width"] >= 760 else 1
        rows = (len(cells) + columns - 1) // columns
        for index, (title, control) in enumerate(cells):
            place, line = divmod(index, rows)
            name = label(title, xalign=0, wrap=True, max_width_chars=26)
            name.set_hexpand(True)
            self.edit_options.attach(name, place * 2, line, 1, 1)
            control.set_valign(Gtk.Align.CENTER)
            control.set_size_request(176 if columns == 2 else -1, -1)
            self.edit_options.attach(control, place * 2 + 1, line, 1, 1)
        column.add(mark(label(self.tr("Panel modules", "Модулі панелі"), xalign=0), "ml-editor-section"))
        self.edit_modules = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        column.add(self.edit_modules)
        self.load_edit_rows()
        return self.edit_widgets["height"]

    def load_edit_rows(self):
        used = set()
        self.edit_rows = []
        for zone in ZONES:
            for name in self.edit_next[zone]:
                self.edit_rows.append([name, zone])
                used.add(name)
        self.edit_rows.extend([name, "hidden"] for name in MODULES if name not in used)
        self.render_edit_rows()

    def render_edit_rows(self, focus=None):
        replace_contents(self.edit_modules)
        zones = (*ZONES, "hidden")
        titles = {**{zone: self.tr(*SIDE_NAMES[zone]) for zone in ZONES}, "hidden": self.tr("Hidden", "Приховано")}
        for index, (name, zone) in enumerate(self.edit_rows):
            module = self.tr(*MOD_NAMES[name])
            tint = MODULE_TINTS.get(name, "sky")
            row = mark(Gtk.Box(spacing=8), "ml-chrome-tile", "ml-module-row", "ml-" + tint)
            row.pack_start(mark(icon(MODULE_GLYPHS[name], 20), "ml-chrome-glyph"), False, False, 0)
            row.pack_start(mark(label(module, xalign=0, ellipsize=Pango.EllipsizeMode.END, width_chars=12),
                                "ml-detail-title"), True, True, 0)
            segment = mark(Gtk.Box(spacing=2, valign=Gtk.Align.CENTER), "ml-segment")
            group = None
            for choice in zones:
                toggle = mark(Gtk.RadioButton.new_with_label_from_widget(group, titles[choice]), "ml-button")
                toggle.set_mode(False)
                group = group or toggle
                toggle.get_accessible().set_name(f"{module} · {titles[choice]}")
                toggle.set_active(choice == zone)
                toggle.connect("toggled", lambda button, row_name=name, value=choice:
                               button.get_active() and self.edit_zone(row_name, value))
                segment.add(toggle)
            row.pack_start(segment, False, False, 0)
            for direction, glyph, en, uk in ((-1, "arrow-up", f"Move {module} earlier", f"Перемістити «{module}» раніше"),
                                             (1, "arrow-down", f"Move {module} later", f"Перемістити «{module}» пізніше")):
                move = mark(button(self.tr(en, uk), lambda row_name=name, step=direction: self.reorder_edit(row_name, step),
                                   glyph), "ml-detail-control", "ml-header-action")
                move.set_valign(Gtk.Align.CENTER)
                target = index + direction
                move.set_sensitive(0 <= target < len(self.edit_rows) and self.edit_rows[target][1] == zone)
                row.pack_start(move, False, False, 0)
                if focus == (name, direction):
                    GLib.idle_add(lambda widget=move: widget.grab_focus() and False)
            self.edit_modules.add(row)
        self.edit_modules.show_all()

    def edit_zone(self, name, zone):
        row = next(row for row in self.edit_rows if row[0] == name)
        if row[1] == zone:
            return
        # A module joins the end of its new zone.
        self.edit_rows.remove(row)
        row[1] = zone
        last = max((index for index, item in enumerate(self.edit_rows) if item[1] == zone), default=None)
        if last is None:
            order = (*ZONES, "hidden")
            last = max((index for index, item in enumerate(self.edit_rows)
                        if order.index(item[1]) < order.index(zone)), default=-1)
        self.edit_rows.insert(last + 1, row)
        self.edit_from_rows()
        GLib.idle_add(lambda: self.popup_kind == "editor" and self.render_edit_rows() and False)

    def edit_from_rows(self):
        for zone in ZONES:
            self.edit_next[zone] = [name for name, side in self.edit_rows if side == zone]
        self.edit_next["hidden"] = [name for name, side in self.edit_rows if side == "hidden"]
        self.set_profile(self.edit_next)
        self.edit_preview_hint()

    def reorder_edit(self, name, direction):
        index = next(index for index, row in enumerate(self.edit_rows) if row[0] == name)
        target = index + direction
        if 0 <= target < len(self.edit_rows) and self.edit_rows[target][1] == self.edit_rows[index][1]:
            self.edit_rows[index], self.edit_rows[target] = self.edit_rows[target], self.edit_rows[index]
            self.edit_from_rows()
            self.render_edit_rows(focus=(name, direction))

    def edit_value(self, key, value):
        self.edit_next[key] = value
        self.set_profile(self.edit_next)
        self.edit_preview_hint()

    def apply_editor(self):
        try:
            self.edit_saved = deepcopy(self.desktop.profiles.data)
            self.desktop.profiles.set_panel(self.identity, self.edit_next, self.edit_all.get_active())
            for bar in self.desktop.bars.values():
                bar.set_profile(self.desktop.profiles.panel(bar.identity))
            self.edit_original = deepcopy(self.profile)
            self.edit_message.set_text(self.tr("Panel settings saved", "Налаштування панелі збережено"))
        except UI_ERRORS as error:
            self.edit_message.set_text(str(error))

    def undo_editor(self):
        try:
            self.desktop.profiles.write(**dict(panel_defaults=self.edit_saved.get("panel_defaults", {}),
                                               panels=self.edit_saved.get("panels", {})))
        except UI_ERRORS as error:
            self.edit_message.set_text(str(error))
            return
        for bar in self.desktop.bars.values():
            bar.set_profile(self.desktop.profiles.panel(bar.identity))
        self.edit_original = deepcopy(self.profile)
        self.edit_next = deepcopy(self.profile)
        self.reset_controls()

    def reset_editor(self):
        self.edit_next = deepcopy(DEFAULT_PANEL)
        self.reset_controls()

    def reset_controls(self):
        next_profile = deepcopy(self.edit_next)
        for key, widget in self.edit_widgets.items():
            if isinstance(widget, Gtk.SpinButton):
                widget.set_value(next_profile[key])
            else:
                widget.set_active_id(next_profile[key])
        self.edit_next = next_profile
        self.load_edit_rows()
        self.set_profile(self.edit_next)

    def save_layout(self):
        try:
            self.desktop.profiles.save_layout(self.desktop.outputs, self.desktop.profiles.keys(self.desktop.outputs))
            self.edit_message.set_text(self.tr("Display layout saved", "Розміщення моніторів збережено"))
        except UI_ERRORS as error:
            self.edit_message.set_text(str(error))

    def bindings(self):
        """Keyboard shortcuts in the chrome's glass (render 19): Profile and Diagnostics pills, the profile's
        Shortcut -> Action table, an Import preview card and Cancel / Apply. The profile text stays the one
        source of truth: the table edits its bindsym lines in place, Diagnostics shows it whole."""
        mark(self.popup_body, "ml-editor", "ml-shortcuts")
        rect = self.output["rect"]
        width = min(880, rect["width"] - 24)
        self.popup_body.set_size_request(width, -1)
        title = self.tr("Keyboard shortcuts", "Клавіатурні скорочення")
        self.popup.get_accessible().set_name(title)
        self.sheet_heading(title, "keyboard")
        path = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")
        direct = self.desktop.direct
        snap = bool(direct and direct.supports_snap)
        importer = NativeImporter if direct else Importer
        actions = shortcuts.catalog(bool(direct), snap)
        state = {"imported": None, "blocked": None, "building": False, "current": None, "rows": []}
        sources = {dialect: path / dialect / "config" for dialect in ("i3", "sway")}

        # The pills and the importer.
        bar = Gtk.Box(spacing=8)
        tabs = mark(Gtk.Box(spacing=6, valign=Gtk.Align.CENTER), "ml-tabs")
        stack = Gtk.Stack(transition_type=Gtk.StackTransitionType.CROSSFADE, transition_duration=120,
                          vhomogeneous=False)
        pills = {}
        group = None
        for page, text in (("profile", self.tr("Profile", "Профіль")), ("diagnostics", self.tr("Diagnostics", "Діагностика"))):
            pill = mark(Gtk.RadioButton.new_with_label_from_widget(group, text), "ml-button", "ml-tab")
            pill.set_mode(False)
            group = group or pill
            pill.connect("toggled", lambda widget, name=page: widget.get_active() and show_page(name))
            pills[page] = pill
            tabs.add(pill)
        bar.pack_start(tabs, False, False, 0)
        import_button = mark(button(self.tr("Import i3/Sway config", "Імпортувати конфігурацію i3/Sway"),
                                    lambda: import_profiles(), "upload", show_label=True), "ml-detail-control")
        import_button.set_sensitive(any(source.exists() for source in sources.values()))
        if not import_button.get_sensitive():
            import_button.set_tooltip_text(self.tr("No i3 or Sway configuration in ~/.config",
                                                   "У ~/.config немає конфігурації i3 або Sway"))
        bar.pack_end(import_button, False, False, 0)
        self.popup_body.pack_start(bar, False, False, 0)

        # Profile: the table card and the Import preview card.
        profile_page = Gtk.Box(spacing=12)
        table_card = mark(Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8), "ml-chrome-tile",
                          "ml-detail-tile", "ml-shortcut-card")
        table_card.pack_start(mark(label(self.tr("Profile", "Профіль"), xalign=0), "ml-card-title"), False, False, 0)
        chooser_row = Gtk.Box(spacing=8)
        chooser = mark(Gtk.ComboBoxText(), "ml-shortcut-profile")
        chooser.get_accessible().set_name(self.tr("Keyboard profile", "Профіль клавіш"))
        chooser_row.pack_start(chooser, True, True, 0)
        controls = {}
        for key, glyph, en, uk in (("new", "plus", "New profile", "Новий профіль"),
                                   ("copy", "copy", "Copy profile", "Копіювати профіль"),
                                   ("delete", "trash", "Delete profile", "Видалити профіль")):
            control = mark(button(self.tr(en, uk), lambda which=key: profile_action(which), glyph),
                           "ml-detail-control", "ml-header-action")
            control.set_valign(Gtk.Align.CENTER)
            controls[key] = control
            chooser_row.pack_start(control, False, False, 0)
        table_card.pack_start(chooser_row, False, False, 0)
        header = mark(Gtk.Box(spacing=10, homogeneous=False), "ml-shortcut-header")
        header.pack_start(mark(label(self.tr("Shortcut", "Скорочення"), xalign=0, width_chars=16), "ml-muted"),
                          False, False, 0)
        header.pack_start(mark(label(self.tr("Action", "Дія"), xalign=0), "ml-muted"), True, True, 0)
        table_card.pack_start(header, False, False, 0)
        table = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        table_scroll = mark(Gtk.ScrolledWindow(), "ml-scroll")
        table_scroll.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        reserved = (16 if self.fullscreen else self.top_reserve() + (self.bottom_size or (0, 0))[1] + 24) + 300
        table_scroll.set_min_content_height(min(260, max(120, rect["height"] - reserved)))
        table_scroll.set_max_content_height(max(120, rect["height"] - reserved))
        table_scroll.set_propagate_natural_height(True)
        table_scroll.add(table)
        table_card.pack_start(table_scroll, True, True, 0)
        profile_page.pack_start(table_card, True, True, 0)
        preview_card = mark(Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6), "ml-chrome-tile",
                            "ml-detail-tile", "ml-shortcut-card")
        preview_card.set_size_request(min(300, width // 3), -1)
        preview_card.pack_start(mark(label(self.tr("Import preview", "Попередній перегляд імпорту"), xalign=0),
                                     "ml-card-title"), False, False, 0)
        preview_body = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=4)
        preview_card.pack_start(preview_body, True, True, 0)
        profile_page.pack_start(preview_card, False, False, 0)
        stack.add_named(profile_page, "profile")

        # Diagnostics: the importer's report and the whole profile text.
        diagnostics_page = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10)
        preview = mark(Gtk.TextView(monospace=True, wrap_mode=Gtk.WrapMode.NONE), "ml-shortcut-text")
        report = mark(Gtk.TextView(monospace=True, editable=False, wrap_mode=Gtk.WrapMode.WORD_CHAR), "ml-shortcut-text")
        preview.get_accessible().set_name(self.tr("Mainline keybindings profile", "Профіль клавіш Mainline"))
        report.get_accessible().set_name(self.tr("Import diagnostics", "Діагностика імпорту"))
        for view, heading_text, height in ((report, self.tr("Import diagnostics", "Діагностика імпорту"), 90),
                                           (preview, self.tr("Profile text", "Текст профілю"), 170)):
            card = mark(Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6), "ml-chrome-tile", "ml-detail-tile",
                        "ml-shortcut-card")
            card.pack_start(mark(label(heading_text, xalign=0), "ml-card-title"), False, False, 0)
            scrolled = mark(Gtk.ScrolledWindow(), "ml-scroll")
            scrolled.set_min_content_height(height)
            scrolled.add(view)
            card.pack_start(scrolled, True, True, 0)
            diagnostics_page.pack_start(card, view is preview, True, 0)
        stack.add_named(diagnostics_page, "diagnostics")
        self.popup_body.pack_start(stack, True, True, 0)

        # Footer: the message, Cancel and Apply.
        footer = Gtk.Box(spacing=8, margin_top=2)
        message = mark(label(wrap=True, xalign=0, max_width_chars=60), "ml-muted")
        footer.pack_start(message, True, True, 0)
        cancel = mark(button(self.tr("Cancel", "Скасувати"), self.dismiss), "ml-detail-control")
        confirm = mark(button(self.tr("Apply", "Застосувати"), lambda: apply_profile()), "ml-detail-control", "ml-primary")
        confirm.set_size_request(120, -1)
        cancel.set_size_request(110, -1)
        footer.pack_end(confirm, False, False, 0)
        footer.pack_end(cancel, False, False, 0)
        self.popup_body.pack_start(footer, False, False, 0)

        # The profiles: named drafts beside the applied text.
        applied = ""
        if direct:
            saved = read_settings(native_profile_path()).get("text", "")
            applied = saved if isinstance(saved, str) else ""
        else:
            try:
                applied = profile_path().read_text(encoding="utf-8")
            except (OSError, UnicodeError):
                pass
        if not any(line.strip() and not line.lstrip().startswith("#") for line in applied.splitlines()):
            # No profile yet: the table starts from the session's own shortcuts.
            applied = shortcuts.default_text(bool(direct), snap)
        default_name = self.tr("Default", "Типовий")
        active, drafts = shortcuts.load_profiles()
        if not drafts:
            drafts = {default_name: applied}
            active = default_name
        elif active is None:
            active = next(iter(drafts))
        drafts[active] = applied  # the active profile is the one the session runs

        def text():
            buffer = preview.get_buffer()
            return buffer.get_text(*buffer.get_bounds(), False)

        def set_text(value):
            state["building"] = True
            preview.get_buffer().set_text(value)
            state["building"] = False

        def fill_chooser(selected):
            state["building"] = True
            chooser.remove_all()
            for name in drafts:
                chooser.append(name, name)
            chooser.set_active_id(selected)
            state["building"] = False
            state["current"] = selected
            controls["delete"].set_sensitive(len(drafts) > 1)

        def action_label(key, command):
            entry = next((item for item in actions if item[0] == key), None)
            return self.tr(entry[1], entry[2]) if entry else command

        def build_table():
            replace_contents(table)
            state["rows"] = shortcuts.rows(text())
            if not state["rows"]:
                table.add(mark(label(self.tr("This profile has no shortcuts of its own. Its text is under Diagnostics.",
                                             "У цьому профілі немає власних скорочень. Його текст — у «Діагностиці»."),
                                     xalign=0, wrap=True, max_width_chars=46), "ml-muted"))
            for row in state["rows"]:
                line = Gtk.Box(spacing=10)
                chord = mark(Gtk.Entry(text=shortcuts.display_chord(row.key), width_chars=14), "ml-shortcut-key")
                chosen = shortcuts.action_of(row.command, actions)
                name = action_label(chosen, row.command)
                chord.get_accessible().set_name(self.tr(f"Shortcut for {name}", f"Скорочення для «{name}»"))
                choice = mark(Gtk.ComboBoxText(), "ml-shortcut-action")
                for cell in choice.get_cells():
                    cell.set_property("ellipsize", Pango.EllipsizeMode.END)
                for key, en, uk, _ in actions:
                    choice.append(key, self.tr(en, uk))
                if chosen is None:
                    choice.append("custom", row.command[:60])
                choice.set_active_id(chosen or "custom")
                choice.get_accessible().set_name(self.tr(f"Action for {chord.get_text()}",
                                                         f"Дія для {chord.get_text()}"))
                chord.connect("changed", lambda entry, item=row: edit_row(item, chord=entry))
                choice.connect("changed", lambda widget, item=row: edit_row(item, action=widget.get_active_id()))
                line.pack_start(chord, False, False, 0)
                line.pack_start(choice, True, True, 0)
                table.add(line)
            table.show_all()

        def edit_row(row, chord=None, action=None):
            if state["building"]:
                return
            if chord is not None:
                typed = chord.get_text()
                key = shortcuts.parse_chord(typed)
                chord.get_style_context().remove_class("ml-invalid")
                if typed.strip() and key is None:
                    chord.get_style_context().add_class("ml-invalid")
                    message.set_text(self.tr("Write a shortcut as Super+Space or Ctrl+Alt+T",
                                             "Запишіть скорочення як Super+Space або Ctrl+Alt+T"))
                    return
                row.key = key or ""
            if action is not None and action != "custom":
                row.command = next(command for key, _, _, command in actions if key == action)
            line = row.render() if row.key else ""
            state["building"] = True
            preview.get_buffer().set_text(shortcuts.replace_line(text(), row.line, line))
            state["building"] = False
            message.set_text("")

        def show_preview(imported=None):
            replace_contents(preview_body)
            if imported is None:
                found = [str(source).replace(str(Path.home()), "~", 1) for source in sources.values() if source.exists()]
                note = (self.tr("Import reads these files as data and shows which shortcuts this session supports:",
                                "Імпорт читає ці файли як дані й показує, які скорочення підтримує цей сеанс:")
                        if found else self.tr("No i3 or Sway configuration was found in ~/.config.",
                                              "У ~/.config не знайдено конфігурації i3 або Sway."))
                preview_body.add(mark(label(note, xalign=0, wrap=True, max_width_chars=32), "ml-muted"))
                for source in found:
                    preview_body.add(mark(label(source, xalign=0, ellipsize=Pango.EllipsizeMode.MIDDLE), "ml-compact"))
                preview_body.show_all()
                return
            preview_body.add(mark(label(self.tr("Supported bindings", "Підтримувані прив’язки"), xalign=0), "ml-muted"))
            final = list(imported.final.values())
            for binding in final[:6]:
                row = Gtk.Box(spacing=8)
                row.pack_start(mark(icon("check", 16), "ml-chrome-glyph", "ml-shortcut-ok"), False, False, 0)
                spoken = action_label(shortcuts.action_of(binding.command, actions), binding.command)
                row.pack_start(mark(label(f"{shortcuts.display_chord(binding.key)}  →  {spoken}", xalign=0,
                                          ellipsize=Pango.EllipsizeMode.END), "ml-compact"), True, True, 0)
                preview_body.add(row)
            if len(final) > 6:
                preview_body.add(mark(label(self.tr(f"and {len(final) - 6} more", f"і ще {len(final) - 6}"), xalign=0),
                                      "ml-muted", "ml-compact"))
            if not final:
                preview_body.add(mark(label(self.tr("None", "Немає"), xalign=0), "ml-compact"))
            problems = [item for item in imported.diagnostics
                        if item.code not in SKIPPED and item.code not in ("autostart_ignored", "non_binding_ignored")]
            if problems:
                preview_body.add(mark(label(self.tr("Unsupported entries", "Непідтримувані записи"), xalign=0,
                                            margin_top=6), "ml-muted"))
                for item in problems[:4]:
                    row = Gtk.Box(spacing=8)
                    row.pack_start(mark(icon("warning", 16), "ml-shortcut-warning"), False, False, 0)
                    row.pack_start(mark(label(f"{item.detail or item.code} — {self.tr('skipped', 'пропущено')}",
                                              xalign=0, wrap=True, max_width_chars=30), "ml-compact"), True, True, 0)
                    preview_body.add(row)
                if len(problems) > 4:
                    preview_body.add(mark(label(self.tr(f"and {len(problems) - 4} more under Diagnostics",
                                                        f"і ще {len(problems) - 4} у «Діагностиці»"), xalign=0),
                                          "ml-muted", "ml-compact"))
            preview_body.show_all()

        def show_page(name):
            if name == "profile":
                build_table()
            stack.set_visible_child_name(name)
            if pills[name].get_active() is False:
                pills[name].set_active(True)

        def choose_profile(widget):
            if state["building"] or not widget.get_active_id():
                return
            drafts[state["current"]] = text()
            state["current"] = widget.get_active_id()
            set_text(drafts[state["current"]])
            state["imported"] = None
            build_table()

        def profile_action(which):
            drafts[state["current"]] = text()
            if which == "new":
                name = shortcuts.new_name(drafts, self.tr("Profile", "Профіль"))
                drafts[name] = shortcuts.default_text(bool(direct), snap)
            elif which == "copy":
                name = shortcuts.copy_name(drafts, state["current"], self.tr("copy", "копія"))
                drafts[name] = text()
            else:
                if len(drafts) < 2:
                    return
                drafts.pop(state["current"])
                name = next(iter(drafts))
            if len(drafts) > shortcuts.MAX_PROFILES:
                drafts.pop(name)
                message.set_text(self.tr("At most 32 profiles", "Не більше 32 профілів"))
                return
            fill_chooser(name)
            set_text(drafts[name])
            state["imported"] = None
            build_table()

        def display_report(imported):
            descriptions = {
                "conflict": self.tr("This definition wins over", "Ця прив’язка має пріоритет над"),
                "exec_on_activation": self.tr("Command runs on shortcut activation", "Команда виконується при натисканні клавіш"),
                "autostart_ignored": self.tr("Autostart skipped", "Автозапуск пропущено"),
                "non_binding_ignored": self.tr("Other config directive skipped", "Іншу директиву пропущено"),
                "dynamic_include": self.tr("Dynamic include skipped", "Динамічний include пропущено"),
                "include_missing": self.tr("Include did not resolve", "Не знайдено файл include"),
                "source_unreadable": self.tr("Cannot read source", "Не вдалося прочитати джерело"),
                "unsupported": self.tr("Unsupported binding", "Непідтримувана прив’язка"),
            }
            lines = [f"{item.display()}  {descriptions[item.code]} {item.detail}" for item in imported.diagnostics]
            if direct:
                lines.extend(f"{binding.key}  →  {binding.path}:{binding.line}" for binding in imported.final.values())
            report.get_buffer().set_text("\n".join(lines))
            message.set_text(self.tr(f"{len(imported.final)} shortcuts in preview", f"Скорочень у перегляді: {len(imported.final)}"))

        def block_import():
            state["blocked"] = text()
            show_page("diagnostics")
            message.set_text(self.tr("Import incomplete. Fix the source and preview again.",
                                     "Імпорт неповний. Виправте джерело та повторіть перегляд."))

        def import_profiles():
            chosen = [(dialect, source) for dialect, source in sources.items() if source.exists()]
            if not chosen:
                message.set_text(self.tr("Choose an i3 or Sway configuration", "Виберіть конфігурацію i3 або Sway"))
                return
            try:
                candidate = importer().import_files(chosen)
                display_report(candidate)
                show_preview(candidate)
                if any(item.code == "source_unreadable" for item in candidate.diagnostics):
                    block_import()
                    return
                state["imported"] = candidate
                state["blocked"] = None
                set_text(candidate.render())
                show_page("profile")
            except UI_ERRORS as error:
                report.get_buffer().set_text(str(error))
                block_import()

        def apply_profile():
            import tempfile
            base = os.environ.get("MAINLINE_SHELL_DESKTOP_CONFIG")
            target = os.environ.get("MAINLINE_SHELL_DESKTOP_RUNTIME")
            if not direct and (not base or not target or not self.desktop.sway):
                message.set_text(self.tr("This compositor can preview the profile. Applying it is unavailable in this session.",
                                         "У цьому сеансі доступний перегляд профілю. Застосування поки недоступне."))
                return
            current = text()
            if current == state["blocked"]:
                block_import()
                return
            imported_preview = state["imported"]
            try:
                if direct and imported_preview is not None and current == imported_preview.render():
                    # Preserve original source locations for an unchanged generated preview.
                    imported = imported_preview
                elif direct:
                    imported = NativeImporter().from_text(current)
                else:
                    with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=target, suffix=".conf") as candidate:
                        candidate.write(current)
                        candidate.flush()
                        imported = Importer().import_files((("sway", Path(candidate.name)),))
            except UI_ERRORS as error:
                message.set_text(str(error))
                return
            display_report(imported)
            if imported is not imported_preview and any(item.code not in SKIPPED for item in imported.diagnostics):
                message.set_text(self.tr("Review unsupported configuration lines before applying",
                                         "Перевірте непідтримувані рядки перед застосуванням"))
                show_page("diagnostics")
                return
            confirm.set_sensitive(False)
            if direct:
                future = self.desktop.pool.submit(apply_native, direct.control, imported)
            else:
                future = self.desktop.pool.submit(apply_config, self.desktop.sway, Path(base), Path(target), imported.render())
            drafts[state["current"]] = current
            chosen_profile = state["current"]

            def finish():
                try:
                    future.result()
                    try:
                        shortcuts.save_profiles(chosen_profile, drafts)
                    except UI_ERRORS as error:
                        print(f"mainline-shell: keyboard profiles: {error}", file=sys.stderr)
                    if direct:
                        self.desktop.shortcuts = shortcut_labels(read_settings(native_profile_path()))
                        for bar in self.desktop.bars.values():
                            bar.set_dock_tooltip()
                    if self.popup_kind == "bindings":
                        message.set_text(self.tr("Shortcuts applied", "Клавіатурні скорочення застосовано"))
                except UI_ERRORS as error:
                    if self.popup_kind == "bindings":
                        report.get_buffer().set_text(str(error))
                        show_page("diagnostics")
                        message.set_text(self.tr("The compositor rejected the profile", "Композитор відхилив профіль"))
                finally:
                    if self.popup_kind == "bindings":
                        confirm.set_sensitive(True)
                return GLib.SOURCE_REMOVE

            future.add_done_callback(lambda _: GLib.idle_add(finish))

        fill_chooser(active)
        set_text(drafts[active])
        chooser.connect("changed", choose_profile)
        show_preview()
        build_table()
        stack.set_visible_child_name("profile")
        self.popup_focus = pills["profile"]

def main():
    if os.environ.get("MAINLINE_SHELL_DESKTOP") != "1":
        sys.exit("Start desktop panels from a Mainline Shell desktop session")
    desktop = Desktop()
    GLib.unix_signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, Gtk.main_quit)
    try:
        Gtk.main()
    finally:
        desktop.close()


if __name__ == "__main__":
    main()
