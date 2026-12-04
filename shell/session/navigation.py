#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Mobile Shell navigation above external Wayland applications."""
import json
import locale
import os
from pathlib import Path
import signal
import socket
import subprocess
import sys

import gi

gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
gi.require_version("GtkLayerShell", "0.1")
from gi.repository import Gdk, Gio, GLib, Gtk, GtkLayerShell, Pango

import desktop_material  # Mainline Soft Glass icons and the Mainline Luma face

from keyboard import Keyboard

PAGES = ("home", "launcher", "windows", "panel")
SYMBOLS = ("go-home-symbolic", "view-grid-symbolic", "window-restore-symbolic", "preferences-system-symbolic")
LABELS = (
    ("Home", "Apps", "Windows", "Panel"),
    ("Дім", "Програми", "Вікна", "Панель"),
    ("Start", "Programme", "Fenster", "Panel"),
    ("Inicio", "Aplicaciones", "Ventanas", "Panel"),
    ("Accueil", "Applications", "Fenêtres", "Panneau"),
    ("Dom", "Aplikacje", "Okna", "Panel"),
)
LANGUAGES = ("en", "uk", "de", "es", "fr", "pl")
PAGE_SIGNALS = dict(zip(PAGES, (signal.SIGUSR2, signal.SIGRTMIN, signal.SIGRTMIN + 1, signal.SIGRTMIN + 2)))


class HandleTouch:
    """Complete a single touch on release and discard interrupted gestures."""

    def __init__(self, navigation):
        self.navigation = navigation
        self.contacts = set()
        self.origin = None
        self.moved = False

    def reset(self, *_):
        self.contacts.clear()
        self.origin = None
        self.moved = False

    def event(self, _widget, event, page):
        kind = event.type
        sequence = event.get_event_sequence()
        if kind == Gdk.EventType.TOUCH_BEGIN:
            self.contacts.add(sequence)
            self.origin = (event.x, event.y) if len(self.contacts) == 1 else None
            self.moved = False
        elif kind == Gdk.EventType.TOUCH_CANCEL:
            self.contacts.discard(sequence)
            self.origin = None
        elif sequence in self.contacts:
            if self.origin is not None:
                x, y = event.x - self.origin[0], event.y - self.origin[1]
                self.moved |= max(abs(x), abs(y)) >= 8
                if kind == Gdk.EventType.TOUCH_END:
                    if self.moved:
                        self.navigation.swipe(x, y)
                    else:
                        self.navigation.go_page(page)
            if kind == Gdk.EventType.TOUCH_END:
                self.contacts.discard(sequence)
                self.origin = None
        return True


class Navigation:
    def __init__(self, shell_pid, *, direct=False):
        self.direct = direct
        self.external_app = False
        self.keyboard = Keyboard(visibility_changed=self.update_bars, direct=direct)
        self.shell_pid = shell_pid
        self.shell_fd = os.pidfd_open(shell_pid)
        self.ready_file = Path(os.environ["XDG_RUNTIME_DIR"]) / "mainline-shell/shell.pid"
        self.display = Gdk.Display.get_default()
        self.windows = {}
        if direct:
            self.supervisor_fd = os.pidfd_open(os.getppid())
            self.control_path = Path(os.environ["MAINLINE_SHELL_MOBILE_CONTROL"])
            self.control = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
            self.control.bind(str(self.control_path))
            self.control_source = GLib.io_add_watch(self.control.fileno(), GLib.PRIORITY_DEFAULT,
                                                    GLib.IO_IN, self.control_event)
        else:
            self.subscription = Gio.Subprocess.new(
                ["swaymsg", "-m", "-r", "-t", "subscribe", '["workspace","output","tick"]'],
                Gio.SubprocessFlags.STDOUT_PIPE,
            )
            self.events = Gio.DataInputStream.new(self.subscription.get_stdout_pipe())
            self.events.read_line_async(GLib.PRIORITY_DEFAULT, None, self.event)
        self.display.connect("monitor-added", lambda *_: self.refresh())
        self.display.connect("monitor-removed", lambda *_: self.refresh())
        self.refresh()

    def control_event(self, _fd, _condition):
        message = self.control.recv(64)
        if message == b"keyboard-toggle":
            self.set_keyboard_visible(not self.keyboard.shown)
        elif message == b"keyboard-hide":
            self.set_keyboard_visible(False)
        elif message == b"preferences-changed":
            self.update_bars()
        elif message == b"external-app-available":
            self.external_app = True
        elif message == b"external-app-unavailable":
            self.external_app = False
            self.set_keyboard_visible(False)
        elif message == b"logout":
            try:
                signal.pidfd_send_signal(self.supervisor_fd, signal.SIGTERM)
            except ProcessLookupError:
                Gtk.main_quit()
        return True

    def select_page(self, page="home"):
        # The renderer publishes its pid after installing the page handlers. The pidfd
        # refers only to the child created by this session's supervisor.
        try:
            if self.ready_file.read_text().strip() == str(self.shell_pid):
                signal.pidfd_send_signal(self.shell_fd, PAGE_SIGNALS[page])
        except (OSError, ValueError):
            pass

    def go_page(self, page):
        if self.direct:
            if self.keyboard.shown:
                self.keyboard.set_visible(False)
            self.select_page(page)
            return
        result = subprocess.run(["swaymsg", "-q", 'workspace "1: Home"'], check=False)
        if result.returncode == 0:
            # Sway delivers the focus event before this request. The page named
            # by the tick takes precedence over the workspace's Home default.
            subprocess.run(["swaymsg", "-q", "-t", "send_tick", f"mainline-{page}"], check=False)

    def set_keyboard_visible(self, visible):
        if not visible or not self.direct or self.external_app:
            self.keyboard.set_visible(visible)

    def preferences(self):
        language = (os.environ.get("LANGUAGE") or locale.getlocale()[0] or "").split(":")[0]
        language = language.split("_")[0].split(".")[0]
        index = LANGUAGES.index(language) if language in LANGUAGES else 0
        path = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")
        try:
            data = json.loads((path / "mainline-shell/settings.json").read_text())
            chosen = data.get("language")
            if type(chosen) is int and 0 <= chosen < len(LANGUAGES):
                index = chosen
            return LABELS[index], data.get("theme") == "daylight"
        except (OSError, ValueError, AttributeError):
            return LABELS[index], False

    def create_bar(self, monitor):
        window = Gtk.Window()
        screen = window.get_screen()
        visual = screen.get_rgba_visual()
        if visual:
            window.set_visual(visual)
        window.set_name("mainline-edge")
        window.set_title("Mainline Shell navigation")
        GtkLayerShell.init_for_window(window)
        if self.direct:
            # The promoted shell overlay covers this bar. The compositor
            # keeps the top layer visible over fullscreen mobile clients.
            GtkLayerShell.set_namespace(window, "mainline-mobile-navigation")
            GtkLayerShell.set_layer(window, GtkLayerShell.Layer.TOP)
        else:
            GtkLayerShell.set_namespace(window, "mainline-navigation")
            GtkLayerShell.set_layer(window, GtkLayerShell.Layer.OVERLAY)
        GtkLayerShell.set_monitor(window, monitor)
        for edge in (GtkLayerShell.Edge.BOTTOM, GtkLayerShell.Edge.LEFT, GtkLayerShell.Edge.RIGHT):
            GtkLayerShell.set_anchor(window, edge, True)
        if self.direct:
            GtkLayerShell.auto_exclusive_zone_enable(window)
        else:
            GtkLayerShell.set_exclusive_zone(window, -1)
        GtkLayerShell.set_keyboard_mode(window, GtkLayerShell.KeyboardMode.NONE)

        row = Gtk.Box(homogeneous=True, spacing=4)
        row.set_name("mainline-pages")
        row.set_margin_start(10)
        row.set_margin_end(10)
        window.add(row)
        css = Gtk.CssProvider()
        css.load_from_data(b"""
            #mainline-edge { background: transparent; }
            /* The direct session reserves this strip: nothing lies beneath it, so
               it paints its own calm ground instead of the compositor's black. */
            #mainline-edge.direct { background: linear-gradient(to bottom, #171b26, #10131b); }
            #mainline-edge.direct.light { background: linear-gradient(to bottom, #e9eef9, #dfe7f6); }
            /* Glass: a light rim and a soft shadow, never a dark outline. */
            #mainline-pages {
                background: rgba(34, 40, 57, 0.92); color: #f0f3f8;
                border: 1px solid rgba(255, 255, 255, 0.16); border-radius: 23px;
                box-shadow: 0 2px 9px rgba(0, 0, 0, 0.34);
                padding: 2px; margin-bottom: 5px;
            }
            #mainline-pages.light {
                background: rgba(247, 249, 255, 0.90); color: #182235;
                border-color: rgba(255, 255, 255, 0.96);
                box-shadow: 0 2px 9px rgba(74, 65, 228, 0.16);
            }
            #mainline-pages button {
                background: transparent; border: 0; color: inherit;
                border-radius: 18px; box-shadow: none; padding: 1px 5px;
                min-width: 0; min-height: 47px; font-size: 13px;
            }
            /* Hover and press glow with the accent's light. */
            #mainline-pages button:hover {
                background: rgba(255, 255, 255, 0.10); box-shadow: 0 0 9px rgba(150, 140, 255, 0.34);
            }
            #mainline-pages button:active {
                background: rgba(255, 255, 255, 0.18); box-shadow: 0 0 13px rgba(150, 140, 255, 0.55);
            }
            #mainline-pages.light button:hover {
                background: rgba(255, 255, 255, 0.70); box-shadow: 0 0 9px rgba(74, 65, 228, 0.22);
            }
            #mainline-pages.light button:active {
                background: rgba(255, 255, 255, 0.95); box-shadow: 0 0 13px rgba(74, 65, 228, 0.36);
            }
            #mainline-pages.keyboard { padding: 0; margin-bottom: 0; border-radius: 11px; }
            #mainline-pages.keyboard button {
                padding: 0; min-height: 22px; border-radius: 10px;
            }
        """ + desktop_material.family_css("#mainline-pages").encode())
        touch = HandleTouch(self)
        window.connect("unmap", touch.reset)
        if self.direct:
            window.get_style_context().add_class("direct")
            # The native lower edge includes the padding around the buttons.
            # A button consumes its own touch before it reaches this fallback.
            window.add_events(Gdk.EventMask.TOUCH_MASK)
            window.connect("touch-event", touch.event, "home")
        window.navigation_widgets = []
        window.navigation_row = row
        for page, glyph in zip(PAGES, SYMBOLS):
            button = Gtk.Button()
            if self.direct:
                button.set_size_request(-1, 48)
            button.set_relief(Gtk.ReliefStyle.NONE)
            button.set_can_focus(False)
            button.connect("clicked", lambda _button, target=page: self.go_page(target))
            button.add_events(Gdk.EventMask.TOUCH_MASK)
            button.connect("touch-event", touch.event, page)
            column = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=1,
                             halign=Gtk.Align.CENTER, valign=Gtk.Align.CENTER)
            icon = desktop_material.themed_icon(glyph, 23) or Gtk.Image.new_from_icon_name(glyph, Gtk.IconSize.MENU)
            label = Gtk.Label(ellipsize=Pango.EllipsizeMode.END)
            label.set_no_show_all(True)
            column.pack_start(icon, False, False, 0)
            column.pack_start(label, False, False, 0)
            button.add(column)
            row.pack_start(button, True, True, 0)
            drag = Gtk.GestureDrag.new(button)
            drag.set_propagation_phase(Gtk.PropagationPhase.CAPTURE)
            drag.connect("begin", self.pointer_begin)
            drag.connect("drag-end", self.drag_end)
            window.navigation_widgets.append((button, icon, label, drag))
        for widget in (window, row, *(parts[0] for parts in window.navigation_widgets)):
            widget.get_style_context().add_provider(css, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        return window

    def update_bars(self):
        if not hasattr(self, "windows"):
            return
        labels, light = self.preferences()
        desktop_material.set_light(light)
        compact = self.keyboard.shown
        for window in self.windows.values():
            style = window.navigation_row.get_style_context()
            for name, enabled in (("light", light), ("keyboard", compact)):
                (style.add_class if enabled else style.remove_class)(name)
            edge = window.get_style_context()
            (edge.add_class if light else edge.remove_class)("light")
            for (button, icon, label, _), text in zip(window.navigation_widgets, labels):
                button.get_accessible().set_name(text)
                label.set_text(text)
                label.set_visible(not compact)
                icon.set_pixel_size(16 if compact else 23)

    def pointer_begin(self, gesture, sequence):
        # GTK identifies mouse events with a null sequence. Touch can end
        # GestureDrag halfway through a stroke when a second finger arrives.
        if sequence is not None:
            gesture.set_sequence_state(sequence, Gtk.EventSequenceState.DENIED)

    def drag_end(self, gesture, x, y):
        if gesture.get_last_updated_sequence() is not None:
            return
        if self.swipe(x, y):
            gesture.set_state(Gtk.EventSequenceState.CLAIMED)

    def swipe(self, x, y):
        if abs(x) >= 24 and abs(x) > abs(y):
            self.set_keyboard_visible(x > 0)
            return True
        if y <= -16 and -y > abs(x):
            self.go_page("launcher")
            return True
        return False

    def refresh(self):
        outputs = {}
        if not self.direct:
            info = subprocess.run(["swaymsg", "-r", "-t", "get_outputs"],
                                  capture_output=True, check=False)
            if info.returncode:
                return
            outputs = {(out["rect"]["x"], out["rect"]["y"]): out.get("current_workspace")
                       for out in json.loads(info.stdout) if out["active"]}
        monitors = {self.display.get_monitor(i) for i in range(self.display.get_n_monitors())}
        for removed in self.windows.keys() - monitors:
            self.windows.pop(removed).destroy()
        for monitor in monitors:
            if monitor not in self.windows:
                self.windows[monitor] = self.create_bar(monitor)
            rect = monitor.get_geometry()
            if outputs.get((rect.x, rect.y)) == "1: Home":
                self.windows[monitor].hide()
            else:
                self.windows[monitor].show_all()
        self.update_bars()

    def event(self, stream, result):
        try:
            line, size = stream.read_line_finish_utf8(result)
            if not size:
                Gtk.main_quit()
                return
            event = json.loads(line)
            payload = event.get("payload", "")
            if payload == "mainline-keyboard":
                self.keyboard.set_visible(not self.keyboard.shown)
            elif payload.startswith("mainline-") and payload[9:] in PAGE_SIGNALS:
                self.select_page(payload[9:])
            elif event.get("change") == "focus" and (event.get("current") or {}).get("name") == "1: Home":
                if self.keyboard.shown:
                    self.keyboard.set_visible(False)
                self.select_page()
            self.refresh()
        except (GLib.Error, ValueError):
            Gtk.main_quit()
            return
        stream.read_line_async(GLib.PRIORITY_DEFAULT, None, self.event)

    def close(self):
        self.keyboard.close()
        if self.direct:
            GLib.source_remove(self.control_source)
            self.control.close()
            self.control_path.unlink(missing_ok=True)
            os.close(self.supervisor_fd)
        else:
            self.subscription.force_exit()
            self.subscription.wait(None)
        os.close(self.shell_fd)


if __name__ == "__main__":
    if not GtkLayerShell.is_supported():
        sys.exit("Mainline Shell navigation requires the compositor layer-shell protocol.")
    direct = sys.argv[1] == "--mobile"
    navigation = Navigation(int(sys.argv[2 if direct else 1]), direct=direct)
    GLib.unix_signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, Gtk.main_quit)
    try:
        Gtk.main()
    finally:
        navigation.close()
