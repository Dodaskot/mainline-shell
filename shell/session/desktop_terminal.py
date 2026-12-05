#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Mainline's desktop terminal window, using a local PTY and a VTE terminal grid."""

import argparse
import os
from pathlib import Path
import pwd
import re
import socket
import sys

import gi

try:
    gi.require_version("Vte", "2.91")
    from gi.repository import Vte
except (ValueError, ImportError):
    # No VTE in this system: the mobile session's Terminal says so in a page
    # of its own (MobileTerminalNotice); the desktop window has no grid to show.
    Vte = None
from desktop_widgets import STRONG_TEXT, Gdk, Gtk, Pango, caption_button, icon, label, mark, style
from gi.repository import Gio, GLib

source_dir = Path(__file__).resolve().parent
if not (source_dir / "desktop.py").exists():
    sys.path.insert(0, str(source_dir.parent))

from common import ShellError, atomic_json
from desktop_state import Sway, placement, read_settings, settings_dir
from theme_store import codec


TERMINAL_FRAME = b"""
    window.ml-terminal-frame:not(.ml-terminal-glass):not(.maximized):not(.fullscreen):not(.tiled),
    window.ml-terminal-frame:not(.ml-terminal-glass):not(.maximized):not(.fullscreen):not(.tiled) decoration {
      border-radius: 26px;
    }
    .ml-terminal-frame .ml-caption {
      padding: 3px 15px 4px; min-height: 40px;
      border-width: 0 0 1px;
      border-radius: 25px 25px 0 0;
    }
    .ml-terminal-frame .ml-caption .ml-caption-button {
      min-width: 38px; min-height: 38px; padding: 0; margin: 0;
      border-width: 1px; border-radius: 12px;
    }
    .ml-terminal-title { font-size: 17px; font-weight: bold; }
    window.ml-terminal-glass { border: none; background: transparent; box-shadow: none; }
    window.ml-terminal-glass decoration,
    window.ml-terminal-glass.maximized, window.ml-terminal-glass.fullscreen {
      border: 1px solid alpha(white, .86); border-radius: 26px;
      background-color: alpha(#d6dcff, .56);
      background-image:
        linear-gradient(119deg, alpha(#eedbff, .56), alpha(#cde7ff, .27) 48%, alpha(#bdf3da, .53)),
        linear-gradient(173deg, alpha(white, .22), alpha(#cde7ff, .18));
    }
    window.ml-terminal-frame.ml-terminal-glass decoration {
      border-color: alpha(#f2edff, .80);
      box-shadow: 0 6px 14px 0 alpha(#3a2f7a, .30), 0 2px 3px 0 alpha(#3a2f7a, .38),
        inset 0 0 1px 2px alpha(#70618f, .61),
        inset 0 0 1px 4px alpha(white, .74),
        inset 2px 0 3px 3px alpha(#eedbff, .75),
        inset -2px 0 3px 3px alpha(#bdf3da, .70),
        inset 0 -2px 3px 3px alpha(#ffe4b3, .64),
        inset 0 0 4px 5px alpha(white, .20);
    }
    /* A translucent groove separates the outer light from the inner highlight. */
    window.ml-terminal-glass:not(.maximized):not(.fullscreen):not(.tiled) decoration {
      border: 3px solid alpha(#d3c4ef, .58);
      background-clip: padding-box;
      box-shadow: 0 0 0 1px alpha(#fcf8ff, .68),
        0 6px 14px 0 alpha(#3a2f7a, .30), 0 2px 3px 0 alpha(#3a2f7a, .38),
        inset 0 0 1px 2px alpha(white, .72),
        inset 2px 0 3px 2px alpha(#eedbff, .61),
        inset -2px 0 3px 2px alpha(#bdf3da, .59),
        inset 0 -2px 3px 2px alpha(#ffe4b3, .50),
        inset 0 0 4px 4px alpha(white, .14);
    }
    .ml-terminal-glass .ml-caption {
      background-color: transparent;
      background-image: linear-gradient(180deg, alpha(white, .12), alpha(white, .04));
      border-color: alpha(white, .36);
      box-shadow: none;
    }
    .ml-terminal-glass.maximized .ml-caption, .ml-terminal-glass.fullscreen .ml-caption {
      background-color: alpha(#d6dcff, .56);
      background-image: linear-gradient(to right, alpha(#eedbff, .56), alpha(#cde7ff, .27) 48%, alpha(#bdf3da, .53));
    }
    .ml-terminal-glass .ml-caption .ml-caption-button {
      border-color: alpha(white, .62);
      background-image: linear-gradient(164deg, alpha(white, .43), alpha(#eedbff, .25));
      box-shadow: inset 0 1px alpha(white, .58), 0 2px 4px alpha(#3a2f7a, .22);
    }
    /* Hovered keys glow, never a line (the owner, 2026-12-03): the chrome's own hover light. */
    .ml-terminal-glass .ml-caption .ml-caption-button:hover {
      background-image: linear-gradient(164deg, alpha(#dbe3ff, .80), alpha(#cde7ff, .35));
      border-color: alpha(white, .70);
      box-shadow: inset 0 0 10px 1px alpha(#4a41e4, .22), 0 0 8px alpha(#4a41e4, .20);
    }
    .ml-terminal-glass .ml-caption .ml-caption-button:active {
      background-image: linear-gradient(164deg, alpha(#dbe3ff, .90), alpha(#4a41e4, .23));
    }
    /* Close glows in one even red tint, no gradient and no red line, as the chrome's and the Shell's own windows. */
    .ml-terminal-glass .ml-caption .ml-close:hover, .ml-terminal-glass .ml-caption .ml-close:active {
      color: #c4192f; background-color: #ffd7dc; background-image: none;
      border-color: alpha(white, .45);
      box-shadow: inset 0 1px alpha(white, .30), 0 0 10px alpha(#ff4b5e, .55);
    }
    .ml-terminal-glass .ml-caption .ml-close:active { color: #a00f25; background-color: #ffbfc6; }
    .ml-terminal-glass scrollbar, .ml-terminal-glass scrollbar trough { background: transparent; }
    .ml-terminal-glass scrollbar slider { background-color: alpha(#58586e, .34); border-color: transparent; }
    .ml-terminal-glass scrollbar slider:hover { background-color: alpha(#58586e, .72); }
    window.ml-terminal-glass.fullscreen {
      border-radius: 0; box-shadow: none;
    }
    .ml-terminal-glass.fullscreen decoration, .ml-terminal-glass.fullscreen .ml-caption {
      border-radius: 0; box-shadow: none;
    }
"""


class GlassTerminal(Vte.Terminal if Vte else Gtk.DrawingArea):
    glass = False

    def do_draw(self, context):
        if not self.glass:
            return Vte.Terminal.do_draw(self, context)
        # VTE clears its default background directly. Isolate that clear so
        # the grid composites over the surrounding GTK material.
        context.push_group()
        result = Vte.Terminal.do_draw(self, context)
        context.pop_group_to_source()
        context.paint()
        return result


class Terminal(Gtk.Application):
    def __init__(self, directory):
        super().__init__(application_id="org.dodaskot.MainlineShell.Terminal", flags=Gio.ApplicationFlags.NON_UNIQUE)
        self.directory = directory
        self.base = settings_dir()
        self.preferences = self.base / "desktop-terminal.json"
        assets = Path(os.environ.get("MAINLINE_SHELL_LIBDIR", source_dir))
        self.colours = read_settings(assets / "desktop-terminal-colours.json")
        self.previous = None
        self.last_settings = None
        self.shell = pwd.getpwuid(os.getuid()).pw_shell or "/bin/sh"
        self.sway = None if os.environ.get("MAINLINE_SHELL_DIRECT") == "1" else Sway()
        self.css = None
        self.term = None
        self.rgba_visual = False

    def tr(self, english, ukrainian):
        chosen = read_settings(self.base / "settings.json").get("language")
        return ukrainian if chosen == 1 or (chosen is None and (os.environ.get("LANGUAGE") or os.environ.get("LANG", "")).startswith("uk")) else english

    def do_activate(self):
        title = self.tr("Terminal", "Термінал")
        self.window = mark(Gtk.ApplicationWindow(application=self, title=title), "ml-window", "ml-terminal-frame")
        screen = self.window.get_screen()
        visual = screen.get_rgba_visual()
        self.rgba_visual = visual is not None and screen.is_composited()
        if self.rgba_visual:
            self.window.set_visual(visual)
        provider = Gtk.CssProvider()
        # The window's name is bold, as on the renders: Luma's Semibold widened (desktop_widgets.STRONG_TEXT).
        provider.load_from_data(TERMINAL_FRAME + b".ml-terminal-title { text-shadow: %s; }\n" % STRONG_TEXT.encode())
        Gtk.StyleContext.add_provider_for_screen(screen, provider, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION + 1)
        self.window.set_default_size(710, 440)
        caption = mark(Gtk.HeaderBar(show_close_button=False, has_subtitle=False, spacing=8), "ml-caption")
        # GtkWindow mirrors its public title into the header bar's own
        # centered title. The left caption instead identifies the app.
        caption.set_custom_title(Gtk.Box())
        caption.pack_start(mark(icon("terminal", 22), "ml-accent"))
        caption_title = mark(label(title, ellipsize=Pango.EllipsizeMode.END, max_width_chars=24), "ml-terminal-title")
        caption.pack_start(caption_title)
        close = caption_button(self.tr("Close window", "Закрити вікно"), self.window.close, "close")
        caption.pack_end(mark(close, "ml-close"))
        self.maximize = caption_button(self.tr("Maximize", "Розгорнути"), self.toggle_size, "maximize")
        caption.pack_end(self.maximize)
        minimize = caption_button(self.tr("Minimize", "Згорнути"), self.minimize, "minimize")
        caption.pack_end(minimize)
        for button in (close, self.maximize, minimize):
            button.set_valign(Gtk.Align.CENTER)
        self.window.set_titlebar(caption)
        self.window.connect("window-state-event", self.window_state_changed)
        self.add_terminal_grid(self.window, title)
        self.start_terminal()

    def add_terminal_grid(self, parent, title, *, mobile=False):
        self.term = GlassTerminal()
        self.term.set_word_char_exceptions("-_./?%&#:@~")
        self.term.set_scroll_on_output(False)
        self.term.set_scroll_on_keystroke(True)
        self.term.get_accessible().set_name(title)
        self.term.connect("key-press-event", self.keys)
        self.term.add_events(Gdk.EventMask.BUTTON_PRESS_MASK)
        self.term.connect("button-press-event", self.menu)
        self.term.connect("window-title-changed", self.title_changed)
        self.term.connect("child-exited", lambda *_: self.window.close())
        # GTK resolves accelerators across keyboard groups. The keyval in the
        # terminal's key event can be Cyrillic at the same physical position.
        for name, accel, run in (("copy", "<Primary><Shift>c", self.copy),
                                 ("paste", "<Primary><Shift>v", self.term.paste_clipboard)):
            action = Gio.SimpleAction.new(name, None)
            action.connect("activate", lambda _, _parameter, invoke=run: invoke())
            self.window.add_action(action)
            self.set_accels_for_action(f"win.{name}", [accel])
        # Keep the VTE and scrollbar allocations inside the rounded corners.
        # The padding uses logical pixels and never depends on the window size.
        if mobile:
            # The normal desktop grid must not be the minimum request when
            # a landscape phone also reserves room for its keyboard.
            self.term.set_size(16, 2)
            viewport = mark(Gtk.ScrolledWindow(hscrollbar_policy=Gtk.PolicyType.NEVER,
                                             vscrollbar_policy=Gtk.PolicyType.AUTOMATIC), "ml-mobile-grid")
            viewport.add(self.term)
            parent.pack_start(viewport, True, True, 0)
            return
        row = Gtk.Box(margin_start=16, margin_end=16, margin_top=12, margin_bottom=16)
        row.pack_start(self.term, True, True, 0)
        row.pack_end(Gtk.Scrollbar(orientation=Gtk.Orientation.VERTICAL, adjustment=self.term.get_vadjustment()), False, False, 0)
        parent.add(row)

    def start_terminal(self):
        self.refresh()
        GLib.timeout_add_seconds(1, self.refresh)
        self.window.show_all()
        self.term.grab_focus()
        self.term.spawn_async(Vte.PtyFlags.DEFAULT, self.directory, [self.shell, "-i"], None,
                              GLib.SpawnFlags.DEFAULT, None, None, -1, None, self.spawned, None)

    def title_changed(self, term):
        name = (term.get_property("window-title") or self.tr("Terminal", "Термінал")).strip()[:256]
        self.window.set_title(name)

    def spawned(self, _term, pid, error, _data):
        if error or pid <= 0:
            self.failure(self.tr("Could not start the login shell", "Не вдалося запустити оболонку входу"))

    def imported_palette(self, code, *, match_interface=False):
        if not code or code in codec.RESERVED or not re.fullmatch(r"[a-z0-9-]{3,23}", code):
            return None
        try:
            colours = codec.read_terminal_colors(self.base / "themes" / f"{code}.theme", match_interface=match_interface)
        except OSError:
            return None
        if colours is None:
            return None
        background, foreground, ansi, light = colours
        palette = [f"#{colour:06x}" for colour in ansi]
        if light and not palette:
            palette = self.colours.get("theme", {}).get("daylight", {}).get("ansi", [])
        return {"bg": f"#{background:06x}", "fg": f"#{foreground:06x}", "ansi": palette}

    def palette(self, settings):
        scheme = settings.get("terminal_scheme")
        theme = settings.get("theme")
        scheme = scheme if isinstance(scheme, str) else None
        theme = theme if isinstance(theme, str) else None
        return (self.colours.get("scheme", {}).get(scheme) or self.imported_palette(scheme)
                or self.colours.get("theme", {}).get(theme) or self.imported_palette(theme, match_interface=True)
                or {"bg": "#0b0e13", "fg": "#e5e9ef", "ansi": []})

    def refresh(self):
        shell = read_settings(self.base / "settings.json")
        terminal = read_settings(self.preferences)
        chosen = self.palette(shell)
        state = (shell, terminal, chosen)
        if state == self.last_settings:
            return GLib.SOURCE_CONTINUE
        self.last_settings = state
        if self.css is not None:
            Gtk.StyleContext.remove_provider_for_screen(Gdk.Screen.get_default(), self.css)
        self.css = style(shell)
        Gtk.StyleContext.add_provider_for_screen(Gdk.Screen.get_default(), self.css, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        daylight_glass = self.rgba_visual and shell.get("theme") == "daylight" and shell.get("effects") != 0
        window_style = self.window.get_style_context()
        if daylight_glass:
            window_style.add_class("ml-terminal-glass")
        else:
            window_style.remove_class("ml-terminal-glass")

        name = terminal.get("font", "Monospace")
        size = terminal.get("size", 11)
        scrollback = terminal.get("scrollback", 10000)
        if not isinstance(name, str) or not name:
            name = "Monospace"
        if type(size) is not int or not 7 <= size <= 30:
            size = 11
        if type(scrollback) is not int or not 100 <= scrollback <= 500000:
            scrollback = 10000
        font = Pango.FontDescription.from_string(name)
        font.set_size(size * Pango.SCALE)
        self.term.set_font(font)
        self.term.set_scrollback_lines(scrollback)
        def rgba(text):
            value = Gdk.RGBA()
            value.parse(text)
            return value

        background = rgba(chosen["bg"])
        self.term.glass = daylight_glass and chosen is self.colours.get("theme", {}).get("daylight")
        if self.term.glass:
            # Only the default background reveals the frame. Explicit terminal
            # schemes and ANSI cell backgrounds keep their configured colours.
            background.alpha = 0
        self.term.set_colors(rgba(chosen["fg"]), background, [rgba(color) for color in chosen["ansi"]])
        return GLib.SOURCE_CONTINUE

    def failure(self, message):
        popup = Gtk.MessageDialog(transient_for=self.window, modal=True, message_type=Gtk.MessageType.INFO,
                                  buttons=Gtk.ButtonsType.CLOSE, text=message)
        popup.connect("response", lambda widget, _: widget.destroy())
        popup.show()

    def toggle_size(self):
        if self.sway is None:
            if self.window.is_maximized():
                self.window.unmaximize()
            else:
                self.window.maximize()
            return
        try:
            self.previous = placement(self.sway, os.getpid(), "maximize", self.previous)
        except (OSError, ValueError):
            self.failure(self.tr("Could not change window size", "Не вдалося змінити розмір вікна"))
            return
        self.update_caption(self.previous is not None)

    def window_state_changed(self, _window, event):
        if self.sway is None and event.changed_mask & Gdk.WindowState.MAXIMIZED:
            self.update_caption(bool(event.new_window_state & Gdk.WindowState.MAXIMIZED))
        return False

    def update_caption(self, maximized):
        caption = self.tr("Restore size", "Відновити розмір") if maximized else self.tr("Maximize", "Розгорнути")
        self.maximize.get_child().destroy()
        self.maximize.add(icon("caption-restore" if maximized else "caption-maximize"))
        self.maximize.get_child().show()
        self.maximize.set_tooltip_text(caption)
        self.maximize.get_accessible().set_name(caption)

    def minimize(self):
        if self.sway is None:
            self.window.iconify()
            return
        try:
            placement(self.sway, os.getpid(), "minimize", self.previous)
        except (OSError, ValueError):
            self.failure(self.tr("Could not minimize the window", "Не вдалося згорнути вікно"))

    def resize_font(self, amount):
        preferences = read_settings(self.preferences)
        size = preferences.get("size", 11)
        size = size if type(size) is int else 11
        size = max(7, min(30, size + amount)) if amount else 11
        try:
            atomic_json(self.preferences, preferences | {"size": size})
            self.refresh()
        except (OSError, ShellError):
            self.failure(self.tr("Could not save terminal preferences", "Не вдалося зберегти налаштування термінала"))

    def keys(self, _term, event):
        modifiers = event.state & Gtk.accelerator_get_default_mod_mask()
        if (event.keyval, modifiers) in ((Gdk.KEY_Menu, 0), (Gdk.KEY_F10, Gdk.ModifierType.SHIFT_MASK)):
            self.show_menu(event, keyboard=True)
            return True
        control = bool(event.state & Gdk.ModifierType.CONTROL_MASK)
        if not control:
            return False
        key = Gdk.keyval_to_lower(event.keyval)
        if key in (Gdk.KEY_plus, Gdk.KEY_equal, Gdk.KEY_KP_Add):
            self.resize_font(1)
        elif key in (Gdk.KEY_minus, Gdk.KEY_KP_Subtract):
            self.resize_font(-1)
        elif key == Gdk.KEY_0:
            self.resize_font(0)
        else:
            return False
        return True

    def copy(self):
        if self.term.get_has_selection():
            self.term.copy_clipboard_format(Vte.Format.TEXT)

    def menu(self, _term, event):
        if event.button != 3:
            return False
        self.show_menu(event)
        return True

    def menu_actions(self):
        return ((self.tr("Copy", "Копіювати"), self.copy),
                (self.tr("Paste", "Вставити"), self.term.paste_clipboard),
                (self.tr("Select all", "Вибрати все"), self.term.select_all),
                (self.tr("Preferences", "Налаштування"), self.configure))

    def show_menu(self, event, *, keyboard=False):
        menu = Gtk.Menu()
        for title, action in self.menu_actions():
            item = Gtk.MenuItem(label=title)
            item.connect("activate", lambda _, run=action: run())
            menu.append(item)
        menu.show_all()
        if keyboard:
            menu.popup_at_widget(self.term, Gdk.Gravity.NORTH_WEST, Gdk.Gravity.NORTH_WEST, event)
            menu.select_first(True)
        else:
            menu.popup_at_pointer(event)

    def configure(self):
        dialog = Gtk.Dialog(title=self.tr("Terminal preferences", "Налаштування термінала"), transient_for=self.window, modal=True)
        dialog.add_button(self.tr("Cancel", "Скасувати"), Gtk.ResponseType.CANCEL)
        dialog.add_button(self.tr("Apply", "Застосувати"), Gtk.ResponseType.APPLY)
        grid = Gtk.Grid(row_spacing=8, column_spacing=8, margin=12)
        prefs = read_settings(self.preferences)
        font = Gtk.FontButton(font_name=self.term.get_font().to_string())
        font.set_use_font(True)
        # VTE keeps the base font upright and applies italics through terminal attributes.
        font.set_filter_func(lambda _family, face, _data: face.describe().get_style() == Pango.Style.NORMAL, None)
        lines = Gtk.SpinButton.new_with_range(100, 500000, 100)
        lines.set_value(self.term.get_scrollback_lines())
        grid.attach(label(self.tr("Font", "Шрифт"), xalign=0), 0, 0, 1, 1)
        grid.attach(font, 1, 0, 1, 1)
        grid.attach(label(self.tr("Scrollback lines", "Рядків історії"), xalign=0), 0, 1, 1, 1)
        grid.attach(lines, 1, 1, 1, 1)
        dialog.get_content_area().add(grid)

        def response(popup, code):
            if code == Gtk.ResponseType.APPLY:
                desc = font.get_font_desc() or self.term.get_font().copy()
                size = max(7, min(30, round(desc.get_size() / Pango.SCALE)))
                desc.unset_fields(Pango.FontMask.SIZE | Pango.FontMask.STYLE)
                prefs.update(font=desc.to_string(), size=size, scrollback=lines.get_value_as_int())
                try:
                    atomic_json(self.preferences, prefs)
                    self.refresh()
                except (OSError, ShellError):
                    self.failure(self.tr("Could not save terminal preferences", "Не вдалося зберегти налаштування термінала"))
            popup.destroy()

        dialog.connect("response", response)
        dialog.show_all()


MOBILE_TERMINAL_ID = "org.dodaskot.MainlineShell.MobileTerminal"
MOBILE_ARROWS = (("←", "Left", "Ліворуч", Gdk.KEY_Left), ("↑", "Up", "Вгору", Gdk.KEY_Up),
                 ("↓", "Down", "Вниз", Gdk.KEY_Down), ("→", "Right", "Праворуч", Gdk.KEY_Right))
MOBILE_TERMINAL_FRAME = b"""
    .ml-mobile-terminal .ml-mobile-command {
      min-height: 46px; min-width: 46px; padding: 0 3px; border-width: 1px;
      border-style: solid; border-radius: 12px; font-size: 15px;
    }
    .ml-mobile-terminal .ml-mobile-grid { padding: 3px 7px; border-radius: 18px; }
    .ml-mobile-terminal .ml-mobile-caption { padding: 3px; border-radius: 16px; }
    .ml-mobile-terminal .ml-mobile-title { font-size: 17px; font-weight: 600; }
    .ml-mobile-terminal .ml-mobile-subtitle { font-size: 13px; }
    window.ml-mobile-terminal.ml-terminal-glass {
      background-color: #e2e4fa;
      background-image: radial-gradient(ellipse at 98% 90%, alpha(#baf0f6, .69), transparent 58%),
        linear-gradient(147deg, #f3e5f5 4%, #ddddfa 45%, #cde7ff);
    }
    .ml-mobile-terminal.ml-terminal-glass .ml-mobile-caption,
    .ml-mobile-terminal.ml-terminal-glass .ml-mobile-grid {
      border: 1px solid alpha(white, .78);
      background-image: linear-gradient(130deg, alpha(#eedbff, .67), alpha(#cde7ff, .66));
      box-shadow: inset 1px 2px 3px alpha(white, .88),
        inset -2px -2px 4px alpha(#bdf3da, .71), 0 3px 8px alpha(#505087, .27);
    }
    .ml-mobile-terminal.ml-terminal-glass .ml-mobile-command {
      color: #1c1c2e; border-color: alpha(white, .79);
      background-image: linear-gradient(170deg, alpha(white, .46), transparent 63%);
      background-color: #cde7ff;
      box-shadow: inset 0 1px 2px alpha(white, .8), 0 2px 5px alpha(#465896, .27);
    }
    .ml-mobile-terminal.ml-terminal-glass .ml-lavender { background-color: #eedbff; }
    .ml-mobile-terminal.ml-terminal-glass .ml-apricot { background-color: #ffe4b3; }
    .ml-mobile-terminal.ml-terminal-glass .ml-mint { background-color: #bdf3da; }
    .ml-mobile-terminal.ml-terminal-glass .ml-aqua { background-color: #baf0f6; }
    .ml-mobile-terminal.ml-terminal-glass .ml-rose { background-color: #ffd6d9; }
    .ml-mobile-terminal.ml-terminal-glass .ml-mobile-command:hover { border-color: #4a41e4; }
    .ml-mobile-terminal.ml-terminal-glass .ml-mobile-command:active { background-color: #c9c4fc; }
    .ml-mobile-terminal.ml-terminal-glass scrollbar, .ml-mobile-terminal.ml-terminal-glass scrollbar trough {
      background: transparent;
    }
    .ml-mobile-terminal.ml-terminal-glass scrollbar slider {
      background-color: alpha(#58586e, .34); border-color: transparent;
    }
"""


def mobile_button(title, action, tint, glyph=None):
    widget = Gtk.Button(label=title if glyph is None else None)
    if glyph is not None:
        widget.add(mark(icon(glyph, 22), "ml-accent"))
    widget.get_accessible().set_name(title)
    widget.set_tooltip_text(title)
    widget.set_focus_on_click(False)
    widget.connect("clicked", lambda *_: action())
    return mark(widget, "ml-mobile-command", "ml-" + tint)


def mobile_window(application, title):
    """The mobile Terminal's undecorated page window and whether it can be translucent."""
    window = mark(Gtk.ApplicationWindow(application=application, title=title), "ml-window", "ml-mobile-terminal")
    window.set_decorated(False)
    window.set_default_size(360, 640)
    screen = window.get_screen()
    visual = screen.get_rgba_visual()
    translucent = visual is not None and screen.is_composited()
    if translucent:
        window.set_visual(visual)
    provider = Gtk.CssProvider()
    provider.load_from_data(MOBILE_TERMINAL_FRAME)
    Gtk.StyleContext.add_provider_for_screen(screen, provider, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION + 2)
    return window, translucent


def mobile_caption(title, subtitle, close):
    caption = mark(Gtk.Box(spacing=5), "ml-mobile-caption")
    caption.pack_start(close, False, False, 0)
    caption.pack_start(mark(icon("terminal", 22), "ml-accent"), False, False, 0)
    titles = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, valign=Gtk.Align.CENTER)
    titles.pack_start(mark(label(title, xalign=0, ellipsize=Pango.EllipsizeMode.END), "ml-mobile-title"),
                      False, False, 0)
    titles.pack_start(mark(label(subtitle, xalign=0, wrap=True, wrap_mode=Pango.WrapMode.WORD_CHAR),
                           "ml-mobile-subtitle"), False, False, 0)
    caption.pack_start(titles, True, True, 0)
    return caption


class MobileTerminalNotice(Gtk.Application):
    """The mobile Terminal page of a system without VTE: what is missing and how to get it.

    The mobile session opens this instead of Recovery's shell page, which is not
    part of the shell and cannot run under the Android preview at all.
    """
    PACKAGE = "gir1.2-vte-2.91"

    def __init__(self):
        super().__init__(application_id=MOBILE_TERMINAL_ID, flags=Gio.ApplicationFlags.DEFAULT_FLAGS)
        self.base = settings_dir()
        self.window = None

    tr = Terminal.tr

    def do_activate(self):
        if self.window is not None:
            self.window.present()
            return
        title = self.tr("Terminal", "Термінал")
        self.window, translucent = mobile_window(self, title)
        shell = read_settings(self.base / "settings.json")
        Gtk.StyleContext.add_provider_for_screen(Gdk.Screen.get_default(), style(shell),
                                                 Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        if translucent and shell.get("theme") == "daylight" and shell.get("effects") != 0:
            self.window.get_style_context().add_class("ml-terminal-glass")
        page = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=4, margin=6)
        close = mobile_button(self.tr("Close terminal", "Закрити термінал"), self.window.close,
                              "lavender", "go-previous-symbolic")
        page.pack_start(mobile_caption(title, self.tr("Not available", "Недоступний"), close), False, False, 0)
        notice = mark(Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10, margin=14), "ml-mobile-grid")
        notice.get_accessible().set_name(self.tr("Terminal is not available", "Термінал недоступний"))
        heading = self.tr("The terminal component is not installed", "Компонент термінала не встановлено")
        reason = self.tr(
            "Terminal draws its text grid with VTE, and this system does not have VTE for Python.",
            "Термінал малює свою текстову сітку через VTE, а в цій системі немає VTE для Python.")
        remedy = self.tr(
            f"Install the package {self.PACKAGE} (vte3 on Arch Linux), then open Terminal again.",
            f"Встановіть пакет {self.PACKAGE} (vte3 в Arch Linux) і відкрийте Термінал знову.")
        notice.pack_start(mark(label(heading, xalign=0, wrap=True, wrap_mode=Pango.WrapMode.WORD_CHAR),
                               "ml-mobile-title"), False, False, 0)
        for text in (reason, remedy):
            line = label(text, xalign=0, wrap=True, wrap_mode=Pango.WrapMode.WORD_CHAR)
            line.set_selectable(True)
            notice.pack_start(line, False, False, 0)
        page.pack_start(notice, False, False, 0)
        footer = Gtk.Box(homogeneous=True, spacing=5)
        footer.pack_start(mobile_button(self.tr("Close", "Закрити"), self.window.close, "apricot"), True, True, 0)
        page.pack_end(footer, False, False, 0)
        viewport = Gtk.ScrolledWindow(hscrollbar_policy=Gtk.PolicyType.NEVER,
                                      vscrollbar_policy=Gtk.PolicyType.AUTOMATIC)
        viewport.add(page)
        self.window.add(viewport)
        self.window.show_all()


class MobileTerminal(Terminal):
    def __init__(self, directory):
        super().__init__(directory)
        self.set_application_id(MOBILE_TERMINAL_ID)
        self.set_flags(Gio.ApplicationFlags.DEFAULT_FLAGS)
        self.preferences = self.base / "mobile-terminal.json"

    def button(self, title, action, tint, glyph=None):
        return mobile_button(title, action, tint, glyph)

    def do_activate(self):
        if self.term is not None:
            self.window.present()
            return
        title = self.tr("Terminal", "Термінал")
        self.window, self.rgba_visual = mobile_window(self, title)

        page = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=4, margin=6)
        caption = mobile_caption(title, self.tr("Current user session", "Сеанс поточного користувача"),
                                 self.button(self.tr("Close terminal", "Закрити термінал"),
                                             self.window.close, "lavender", "go-previous-symbolic"))
        self.controls = self.button(self.tr("Terminal controls", "Керування терміналом"),
                                    self.open_controls, "lavender", "sliders")
        caption.pack_end(self.controls, False, False, 0)
        caption.pack_end(self.button(self.tr("Keyboard", "Клавіатура"), self.toggle_keyboard, "aqua"), False, False, 0)
        page.pack_start(caption, False, False, 0)
        self.add_terminal_grid(page, title, mobile=True)
        self.touch_keys = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=5)

        commands = Gtk.Box(homogeneous=True, spacing=5)
        for display, sequence, tint in (("Tab", b"\t", "sky"), ("Esc", b"\x1b", "apricot"),
                                          ("Ctrl+C", b"\x03", "mint"), ("Ctrl+D", b"\x04", "lavender")):
            commands.pack_start(self.button(display, lambda data=sequence: self.send(data), tint), True, True, 0)
        commands.pack_start(self.button(self.tr("Live", "Наживо"), self.live, "aqua"), True, True, 0)
        self.touch_keys.pack_start(commands, False, False, 0)
        arrows = Gtk.Box(homogeneous=True, spacing=5)
        for display, english, ukrainian, key in MOBILE_ARROWS:
            button = self.button(display, lambda keyval=key: self.arrow(keyval), "sky")
            button.get_accessible().set_name(self.tr(english, ukrainian))
            arrows.pack_start(button, True, True, 0)
        self.touch_keys.pack_start(arrows, False, False, 0)
        footer = Gtk.Box(homogeneous=True, spacing=5)
        footer.pack_start(self.button(self.tr("Refresh", "Оновити"), self.refresh, "lavender"), True, True, 0)
        footer.pack_start(self.button(self.tr("Exit terminal", "Вийти з термінала"),
                                      self.window.close, "apricot"), True, True, 0)
        self.touch_keys.pack_start(footer, False, False, 0)
        # Allow the compositor to shrink the page before hiding the touch
        # actions. Their natural height is useful, but never a window limit.
        self.touch_viewport = Gtk.ScrolledWindow(hscrollbar_policy=Gtk.PolicyType.NEVER,
                                                vscrollbar_policy=Gtk.PolicyType.EXTERNAL,
                                                propagate_natural_height=True)
        self.touch_viewport.add(self.touch_keys)
        page.pack_start(self.touch_viewport, False, False, 0)
        viewport = Gtk.ScrolledWindow(hscrollbar_policy=Gtk.PolicyType.NEVER,
                                      vscrollbar_policy=Gtk.PolicyType.EXTERNAL)
        viewport.add(page)
        self.window.add(viewport)
        self.window.connect("size-allocate", self.update_touch_keys)
        self.start_terminal()

    def update_touch_keys(self, _window, size):
        self.touch_viewport.set_visible(size.height >= 330)

    def send(self, data):
        self.term.grab_focus()
        self.term.feed_child(data)

    def arrow(self, keyval):
        self.term.grab_focus()
        press = Gdk.Event.new(Gdk.EventType.KEY_PRESS)
        press.window = self.term.get_window()
        press.keyval = keyval
        press.time = Gtk.get_current_event_time()
        press.set_device(press.window.get_display().get_default_seat().get_keyboard())
        self.term.event(press)

    def live(self):
        scroll = self.term.get_vadjustment()
        scroll.set_value(scroll.get_upper() - scroll.get_page_size())
        self.term.grab_focus()

    def toggle_keyboard(self):
        endpoint = os.environ.get("MAINLINE_SHELL_MOBILE_CONTROL")
        if endpoint:
            try:
                with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as control:
                    control.connect(endpoint)
                    control.send(b"keyboard-toggle")
                self.term.grab_focus()
                return
            except OSError:
                pass
        self.failure(self.tr("Keyboard unavailable", "Клавіатура недоступна"))

    def menu_actions(self):
        actions = super().menu_actions()
        if not self.touch_viewport.get_visible():
            actions += (("Tab", lambda: self.send(b"\t")), ("Esc", lambda: self.send(b"\x1b")),
                        ("Ctrl+C", lambda: self.send(b"\x03")), ("Ctrl+D", lambda: self.send(b"\x04")),
                        (self.tr("Live", "Наживо"), self.live))
            actions += tuple((self.tr(english, ukrainian), lambda keyval=key: self.arrow(keyval))
                             for _display, english, ukrainian, key in MOBILE_ARROWS)
        return actions

    def open_controls(self):
        menu = Gtk.Menu()
        for title, action in self.menu_actions():
            item = Gtk.MenuItem(label=title)
            item.connect("activate", lambda _, invoke=action: invoke())
            menu.append(item)
        menu.show_all()
        menu.popup_at_widget(self.controls, Gdk.Gravity.SOUTH_EAST, Gdk.Gravity.NORTH_EAST, None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--directory", type=Path, default=Path.home())
    parser.add_argument("--mobile", action="store_true", help="Use the direct mobile controls")
    args = parser.parse_args()
    if not args.directory.is_dir():
        parser.error("Choose an existing working directory")
    # The Android preview is a direct mobile session too: its Terminal is this one.
    if args.mobile and (os.environ.get("MAINLINE_SHELL_DIRECT") != "1" or
                        os.environ.get("MAINLINE_SHELL_SESSION_PROFILE") != "mobile"):
        parser.error("The mobile terminal requires a direct mobile session")
    GLib.set_prgname(MOBILE_TERMINAL_ID if args.mobile else "org.dodaskot.MainlineShell.Terminal")
    if Vte is None:
        if not args.mobile:
            sys.exit("Mainline Terminal needs VTE 2.91 for Python (gir1.2-vte-2.91, or vte3 on Arch Linux)")
        print("Mainline Terminal: VTE 2.91 for Python is not installed; showing the notice page", file=sys.stderr)
        return MobileTerminalNotice().run(["mainline-terminal"])
    instance = (MobileTerminal if args.mobile else Terminal)(str(args.directory.resolve()))
    return instance.run(["mainline-terminal"])


if __name__ == "__main__":
    sys.exit(main())
