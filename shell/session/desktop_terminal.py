#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Mainline's desktop terminal window, using a local PTY and a VTE terminal grid."""

import argparse
import os
from pathlib import Path
import pwd
import re
import sys

import gi

gi.require_version("Vte", "2.91")
from desktop_widgets import Gdk, Gtk, Pango, caption_button, icon, label, mark, style
from gi.repository import Gio, GLib, Vte

source_dir = Path(__file__).resolve().parent
if not (source_dir / "desktop.py").exists():
    sys.path.insert(0, str(source_dir.parent))

from common import ShellError, atomic_json
from desktop_state import Sway, placement, read_settings, settings_dir
from theme_store import codec


TERMINAL_FRAME = b"""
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
    window.ml-terminal-glass decoration {
      box-shadow: 0 6px 14px 0 alpha(#3a2f7a, .30), 0 2px 3px 0 alpha(#3a2f7a, .38),
        inset 0 1px 2px alpha(white, .90),
        inset 2px 0 3px alpha(#eedbff, .80),
        inset -2px 0 3px alpha(#bdf3da, .70),
        inset 0 -2px 3px alpha(#ffe4b3, .64),
        inset 0 0 0 4px alpha(white, .16);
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
    .ml-terminal-glass .ml-caption .ml-caption-button:hover {
      background-image: linear-gradient(164deg, alpha(#dbe3ff, .80), alpha(#cde7ff, .35));
      border-color: alpha(#4a41e4, .58);
    }
    .ml-terminal-glass .ml-caption .ml-caption-button:active {
      background-image: linear-gradient(164deg, alpha(#dbe3ff, .90), alpha(#4a41e4, .23));
    }
    .ml-terminal-glass .ml-caption .ml-close:hover {
      color: #1c1c2e;
      background-image: linear-gradient(164deg, alpha(#ffd6d9, .92), alpha(#ffd6d9, .50));
      border-color: alpha(#c51d28, .58);
    }
    .ml-terminal-glass scrollbar, .ml-terminal-glass scrollbar trough { background: transparent; }
    .ml-terminal-glass scrollbar slider { background-color: alpha(#58586e, .34); border-color: transparent; }
    .ml-terminal-glass scrollbar slider:hover { background-color: alpha(#58586e, .72); }
    window.ml-terminal-glass.maximized, window.ml-terminal-glass.fullscreen,
    window.ml-terminal-glass.tiled {
      border-radius: 0; box-shadow: none;
    }
    .ml-terminal-glass.maximized decoration, .ml-terminal-glass.fullscreen decoration,
    .ml-terminal-glass.tiled decoration, .ml-terminal-glass.maximized .ml-caption,
    .ml-terminal-glass.fullscreen .ml-caption, .ml-terminal-glass.tiled .ml-caption {
      border-radius: 0; box-shadow: none;
    }
"""


class GlassTerminal(Vte.Terminal):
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
        provider.load_from_data(TERMINAL_FRAME)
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
        row = Gtk.Box(margin_start=16, margin_end=16, margin_top=12, margin_bottom=16)
        row.pack_start(self.term, True, True, 0)
        row.pack_end(Gtk.Scrollbar(orientation=Gtk.Orientation.VERTICAL, adjustment=self.term.get_vadjustment()), False, False, 0)
        self.window.add(row)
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

    def show_menu(self, event, *, keyboard=False):
        menu = Gtk.Menu()
        for title, action in (
                (self.tr("Copy", "Копіювати"), self.copy),
                (self.tr("Paste", "Вставити"), self.term.paste_clipboard),
                (self.tr("Select all", "Вибрати все"), self.term.select_all),
                (self.tr("Preferences", "Налаштування"), self.configure)):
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


def main():
    GLib.set_prgname("org.dodaskot.MainlineShell.Terminal")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--directory", type=Path, default=Path.home())
    args = parser.parse_args()
    if not args.directory.is_dir():
        parser.error("Choose an existing working directory")
    instance = Terminal(str(args.directory.resolve()))
    return instance.run(["mainline-terminal"])


if __name__ == "__main__":
    sys.exit(main())
