#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Shared GTK surfaces, icons and palette for the desk and its own windows."""

import gi

gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
gi.require_version("GtkLayerShell", "0.1")
from gi.repository import Gdk, Gtk, GtkLayerShell, Pango


# Match the accent and foreground used by the Shell renderer for each palette.
# GTK widgets provide accessibility and native text input on the desktop.
PALETTES = {
    "daylight": ("#1c1c2e", "#58586e", "#4a41e4", "#eee9fc", "#cedef3", "#9b9bb6", "#f7f4fd"),
    "graphite": ("#f4f5f7", "#a0a8b5", "#ff9a4b", "#2c3037", "#14161b", "#646871", "#0e1013"),
    "aurora": ("#eff7ff", "#a2bdd8", "#50e5df", "#173a53", "#22164b", "#60859f", "#090f2d"),
    "amoled": ("#f5f5f5", "#a6a6a6", "#4ae6d6", "#161d1e", "#040506", "#566665", "#000000"),
}
PATHS = {
    "stack": (((3, 8), (12, 3), (21, 8), (12, 13), (3, 8)),
              ((3, 12), (12, 17), (21, 12)), ((3, 16), (12, 21), (21, 16))),
    "restore": (((5, 8), (16, 8), (16, 19), (5, 19), (5, 8)),
                ((9, 8), (9, 4), (20, 4), (20, 15), (16, 15))),
    "maximize": (((5, 5), (19, 5), (19, 19), (5, 19), (5, 5)),),
    "minimize": (((5, 12), (19, 12)),),
    "close": (((6, 6), (18, 18)), ((6, 18), (18, 6))),
    "caption-minimize": (((12, 5), (12, 14)), ((8, 11), (12, 15), (16, 11)),
                         ((6, 19.5), (18, 19.5))),
    "caption-maximize": (((14, 5), (19, 5), (19, 10)), ((19, 5), (14, 10)),
                         ((10, 19), (5, 19), (5, 14)), ((5, 19), (10, 14))),
    "caption-restore": (((5, 5), (10, 10)), ((6, 10), (10, 10), (10, 6)),
                        ((19, 19), (14, 14)), ((18, 14), (14, 14), (14, 18))),
    "caption-close": (((6.5, 6.5), (17.5, 17.5)), ((17.5, 6.5), (6.5, 17.5))),
    "caption-snap-left": (((3, 5), (21, 5), (21, 19), (3, 19), (3, 5)),
                          ((12, 5), (12, 19)), ((8, 9.5), (5.5, 12), (8, 14.5))),
    "caption-snap-right": (((3, 5), (21, 5), (21, 19), (3, 19), (3, 5)),
                           ((12, 5), (12, 19)), ((16, 9.5), (18.5, 12), (16, 14.5))),
    "caption-unsnap": (((5, 6), (19, 6), (19, 18), (5, 18), (5, 6)),
                       ((9, 12), (15, 12)), ((11, 10), (9, 12), (11, 14)), ((13, 10), (15, 12), (13, 14))),
    "workspaces": (((8, 6), (4, 9), (4, 20), (20, 20), (20, 9), (16, 6)),
                  ((8, 6), (8, 4), (16, 4), (16, 6), (8, 6))),
    "sliders": (((3, 6), (21, 6)), ((3, 12), (21, 12)), ((3, 18), (21, 18)),
                ((8, 4), (8, 8)), ((16, 10), (16, 14)), ((10, 16), (10, 20))),
}


def palette(settings):
    theme = settings.get("theme")
    if isinstance(theme, str):
        if theme in PALETTES:
            return PALETTES[theme]
        if 3 <= len(theme) <= 23 and all(char in "abcdefghijklmnopqrstuvwxyz0123456789-" for char in theme):
            from display_settings import settings_dir
            from theme_store import codec
            try:
                colors = codec.read_interface_colors(settings_dir() / "themes" / f"{theme}.theme")
            except OSError:
                colors = None
            if colors:
                names = ("text", "muted", "accent", "panel2", "panel", "edge", "bg")
                return tuple(f"#{colors[key]:06x}" for key in names)
    return PALETTES["graphite"]


def style(settings):
    text, muted, accent, glass, shade, rim, background = palette(settings)
    flat = settings.get("effects") == 0
    if flat:
        glass = shade
        rim = shade
    panel_light = "none" if flat else (
        "linear-gradient(150deg, alpha(white, .19), alpha(white, 0) 48%), "
        f"linear-gradient(132deg, alpha({glass}, .98), alpha({shade}, .91) 54%, alpha({glass}, .94))")
    panel_rim = "none" if flat else (
        f"inset 0 1px alpha(white, .53), inset 1px 0 alpha(white, .16), inset 0 -1px alpha({accent}, .32)")
    button_light = "none" if flat else "linear-gradient(166deg, alpha(white, .22), alpha(white, 0) 76%)"
    button_rim = "none" if flat else f"inset 0 1px alpha(white, .35), inset 0 -1px alpha({accent}, .22)"
    selection = f"mix({shade}, {accent}, .36)"
    provider = Gtk.CssProvider()
    provider.load_from_data(f"""
        window.mainline-layer {{ background: transparent; }}
        .ml-top, .ml-handle, .ml-glass, .ml-caption {{
          color: {text}; border: 1px solid alpha({rim}, .95);
          background-color: alpha({shade}, .89);
          background-image: {panel_light}; box-shadow: {panel_rim};
        }}
        .ml-top {{ border-radius: 0 0 10px 10px; padding: 1px 10px; }}
        .ml-handle {{ border-radius: 12px; padding: 0; }}
        .ml-grip {{ background-color: alpha({text}, .62); min-height: 4px; border-radius: 2px; }}
        .ml-glass {{ border-radius: 20px; padding: 12px; }}
        menu, popover {{
          color: {text}; background-color: {shade}; background-image: {panel_light};
          border: 1px solid alpha({rim}, .95); border-radius: 10px; padding: 4px;
          box-shadow: {panel_rim};
        }}
        menuitem {{ color: inherit; border-radius: 6px; }}
        menuitem:hover, menuitem:focus {{ color: {text}; background-color: alpha({accent}, .23); }}
        .ml-glass combobox button, .ml-glass spinbutton {{
          color: {text}; border: 1px solid alpha({rim}, .78); border-radius: 9px;
          background-color: {shade}; background-image: {button_light}; box-shadow: {button_rim};
          text-shadow: none; -gtk-icon-shadow: none;
        }}
        .ml-glass entry, .ml-glass spinbutton entry, .ml-glass spinbutton button {{
          color: {text}; background-color: alpha({shade}, .82); background-image: none;
          outline-color: {accent}; border-color: alpha({rim}, .65); text-shadow: none;
        }}
        .ml-glass entry selection {{ color: {text}; background-color: {selection}; }}
        .ml-glass checkbutton {{ color: {text}; }}
        .ml-glass checkbutton check {{
          color: {text}; background-color: {shade}; background-image: {button_light};
          border: 1px solid mix({rim}, {text}, .28); border-radius: 4px;
          box-shadow: {button_rim}; -gtk-icon-shadow: none;
        }}
        .ml-glass checkbutton check:checked, .ml-glass checkbutton check:indeterminate {{
          background-color: {selection}; background-image: none; border-color: {accent};
        }}
        .ml-glass checkbutton:hover check {{ border-color: {accent}; }}
        .ml-glass checkbutton:focus {{ outline: 1px solid {accent}; outline-offset: 1px; }}
        .ml-glass checkbutton:disabled {{ opacity: .50; }}
        .ml-caption {{ border-radius: 13px 13px 0 0; min-height: 34px; padding: 2px 6px; }}
        .ml-top label, .ml-glass label, .ml-caption label {{ color: inherit; }}
        .ml-top .ml-accent, .ml-glass .ml-accent, .ml-caption .ml-accent {{ color: {accent}; }}
        .ml-top .ml-muted, .ml-glass .ml-muted, .ml-caption .ml-muted {{ color: {muted}; }}
        .ml-heading {{ font-weight: bold; font-size: 1.16em; }}
        .ml-clock {{ font-weight: 600; }}
        .ml-compact {{ font-size: .9em; }}
        .ml-large {{ font-size: 1.1em; }}
        .ml-button {{ color: {text}; padding: 3px 8px; min-height: 0; min-width: 0;
          border: 1px solid alpha({rim}, .62); border-radius: 11px;
          background-color: alpha({glass}, .58);
          background-image: {button_light}; box-shadow: {button_rim};
          text-shadow: none; -gtk-icon-shadow: none;
          transition: background-color 140ms ease-out, border-color 140ms ease-out; }}
        .ml-top .ml-button {{ background: transparent; border-color: transparent; box-shadow: none; }}
        .ml-button:hover {{ background-color: alpha({accent}, .22); border-color: alpha({accent}, .62); }}
        .ml-button:active, .ml-button.ml-active {{ background-color: alpha({accent}, .34); border-color: {accent}; }}
        .ml-button:focus {{ outline-color: {accent}; outline-style: solid; outline-width: 2px; outline-offset: -2px; }}
        .ml-button:disabled {{ opacity: .50; }}
        .ml-button.ml-close:hover {{ background-color: alpha(#c42b41, .32); }}
        .ml-caption .ml-caption-button {{ min-width: 32px; min-height: 28px; padding: 1px 5px;
          border-radius: 9px; color: {text};
          background-image: linear-gradient(172deg, alpha({glass}, .88), alpha({shade}, .88));
          box-shadow: inset 0 1px alpha(white, .32), inset 0 -1px alpha({accent}, .18); }}
        .ml-caption .ml-caption-button:hover {{
          background-image: linear-gradient(172deg, alpha({accent}, .34), alpha({shade}, .88));
          border-color: alpha({accent}, .72);
        }}
        .ml-caption .ml-caption-button:active {{
          background-image: linear-gradient(172deg, alpha({accent}, .45), alpha({shade}, .96));
        }}
        .ml-caption .ml-caption-button.ml-close:hover {{
          color: white; border-color: #b1223c;
          background-image: linear-gradient(172deg, #bc2a44, #79192b);
        }}
        .ml-caption .ml-caption-button.ml-close:active {{
          color: white; background-image: linear-gradient(172deg, #952237, #79192b);
        }}
        .ml-dot {{ min-width: 6px; min-height: 4px; border-radius: 3px; margin: 0 1px; }}
        .ml-dot.ml-running {{ background: {muted}; }} .ml-dot.ml-active {{ background: {accent}; }}
        .ml-displays, .ml-entry {{ color: {text}; background: {shade}; }}
        .ml-detail-device button {{ color: {text}; background: {shade}; border-color: {rim}; }}
        .ml-glass treeview {{ color: {text}; background: {shade}; }}
        .ml-glass treeview header button {{
          color: {text}; background-color: {glass}; background-image: {button_light};
          border-color: {rim}; box-shadow: none; text-shadow: none;
        }}
        .ml-glass list {{ color: {text}; background: transparent; }}
        .ml-glass row:selected {{ background: alpha({accent}, .22); color: {text}; }}
        .ml-glass row:focus {{ outline-color: {accent}; }}
        .ml-glass trough highlight, .ml-glass switch:checked {{ background-color: {accent}; }}
        .ml-scroll, .ml-scroll viewport {{ background-color: transparent; }}
        window.ml-window, .ml-window decoration {{ background: {background}; color: {text}; }}
        """.encode())
    return provider


def mark(widget, *names):
    context = widget.get_style_context()
    for name in names:
        context.add_class(name)
    return widget


def label(text="", **properties):
    return Gtk.Label(label=text, **properties)


def icon(name, size=20):
    if name not in PATHS:
        image = Gtk.Image.new_from_icon_name(name, Gtk.IconSize.MENU)
        image.set_pixel_size(size)
        return image
    drawing = Gtk.DrawingArea()
    drawing.set_size_request(size, size)

    def draw(widget, cr):
        cr.translate((widget.get_allocated_width() - size) / 2, (widget.get_allocated_height() - size) / 2)
        cr.scale(size / 24, size / 24)
        color = widget.get_style_context().get_color(widget.get_state_flags())
        cr.set_source_rgba(color.red, color.green, color.blue, color.alpha)
        cr.set_line_width(1.7)
        cr.set_line_cap(1)
        cr.set_line_join(1)
        for (start, *points) in PATHS[name]:
            cr.move_to(*start)
            for point in points:
                cr.line_to(*point)
            cr.stroke()
        return False

    drawing.connect("draw", draw)
    return drawing


def app_icon(app, fallback, size=24):
    if app is None or app.get_icon() is None:
        return icon(fallback, size)
    image = Gtk.Image.new_from_gicon(app.get_icon(), Gtk.IconSize.BUTTON)
    image.set_pixel_size(size)
    return image


def button(text, activate, symbol=None, *, show_label=False, focus=True):
    widget = mark(Gtk.Button(can_focus=focus), "ml-button")
    if symbol and show_label:
        box = Gtk.Box(spacing=8)
        box.add(icon(symbol))
        box.add(label(text, xalign=0, ellipsize=Pango.EllipsizeMode.END))
        widget.add(box)
    elif symbol:
        widget.add(icon(symbol))
    else:
        widget.set_label(text)
    widget.set_tooltip_text(text)
    widget.get_accessible().set_name(text)
    widget.connect("clicked", lambda w: activate())
    return widget


def caption_button(text, activate, symbol):
    return mark(button(text, activate, f"caption-{symbol}"), "ml-caption-button")


def replace_contents(box):
    for child in box.get_children():
        child.destroy()


def layer(name, monitor, layer_type, anchors, zone, keyboard=GtkLayerShell.KeyboardMode.NONE):
    window = mark(Gtk.Window(decorated=False), "mainline-layer")
    visual = window.get_screen().get_rgba_visual()
    if visual:
        window.set_visual(visual)
    GtkLayerShell.init_for_window(window)
    GtkLayerShell.set_namespace(window, name)
    GtkLayerShell.set_monitor(window, monitor)
    GtkLayerShell.set_layer(window, layer_type)
    for edge in anchors:
        GtkLayerShell.set_anchor(window, getattr(GtkLayerShell.Edge, edge), True)
    GtkLayerShell.set_exclusive_zone(window, zone)
    GtkLayerShell.set_keyboard_mode(window, keyboard)
    return window
