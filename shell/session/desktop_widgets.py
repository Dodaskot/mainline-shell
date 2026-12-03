#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Shared GTK surfaces, icons and palette for the desk and its own windows."""

from math import tau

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
    "home-grid": (((3, 3), (9, 3), (9, 9), (3, 9), (3, 3)), ((15, 3), (21, 3), (21, 9), (15, 9), (15, 3)),
                  ((3, 15), (9, 15), (9, 21), (3, 21), (3, 15)), ((15, 15), (21, 15), (21, 21), (15, 21), (15, 15))),
    "folder": (((3, 19), (3, 5), (10, 5), (12, 8), (21, 8), (21, 19), (3, 19)),),
    "terminal": (((3, 5), (21, 5), (21, 19), (3, 19), (3, 5)),
                 ((6, 9), (9, 12), (6, 15)), ((12, 15), (17, 15))),
    "compass": (((15.5, 8.5), (13.5, 13.5), (8.5, 15.5), (10.5, 10.5), (15.5, 8.5)),),
    "play": (((7, 3), (21, 12), (7, 21), (7, 3)),),
    "pause": (((9, 5), (9, 19)), ((15, 5), (15, 19))),
    "previous": (((6, 5), (6, 19)), ((8, 12), (18, 5), (18, 19), (8, 12))),
    "next": (((18, 5), (18, 19)), ((16, 12), (6, 5), (6, 19), (16, 12))),
    "search": (((15.5, 15.5), (21, 21)),),
    "refresh": (((20, 6), (20, 11), (15, 11)), ((20, 11), (18.7, 7.5), (15.5, 5), (11.5, 4.5),
                 (8, 6), (5.5, 9), (5, 13), (6.6, 16.8), (9.5, 19), (13.5, 19.5), (17, 18), (19, 15))),
    "monitor": (((3, 4), (21, 4), (21, 16), (3, 16), (3, 4)),
                ((12, 16), (12, 21)), ((7, 21), (17, 21))),
    "brightness": (((12, 1.5), (12, 4)), ((12, 20), (12, 22.5)), ((1.5, 12), (4, 12)), ((20, 12), (22.5, 12)),
                   ((4.5, 4.5), (6.2, 6.2)), ((17.8, 17.8), (19.5, 19.5)),
                   ((4.5, 19.5), (6.2, 17.8)), ((17.8, 6.2), (19.5, 4.5))),
    "speaker": (((3, 9), (7, 9), (12, 5), (12, 19), (7, 15), (3, 15), (3, 9)),
                ((15.5, 8), (17, 10), (17.4, 12), (17, 14), (15.5, 16)),
                ((18.5, 5.5), (20.2, 8), (21, 12), (20.2, 16), (18.5, 18.5))),
    "wifi": (((3, 8), (7, 5.5), (12, 4.5), (17, 5.5), (21, 8)),
             ((6, 12), (9, 10), (12, 9.5), (15, 10), (18, 12)),
             ((9, 16), (10.5, 15), (12, 14.5), (13.5, 15), (15, 16))),
    "bluetooth": (((5, 6), (19, 17), (12, 22), (12, 2), (19, 7), (5, 18)),),
    "moon": (((12, 3), (9, 4), (6.4, 6.1), (4.8, 9), (4.5, 12), (5.4, 15.3), (8, 18.3),
              (11.4, 19.5), (15, 19.4), (18, 17.8), (20.4, 14.8), (17, 15.5), (14, 14.7), (11.6, 12.6),
              (10.3, 9.6), (10.3, 6.5), (12, 3)),),
    "notifications": (((5, 17.5), (7.5, 14.5), (7.5, 8), (8.2, 5.6), (10, 4), (12, 3.5),
                       (14, 4), (15.8, 5.6), (16.5, 8), (16.5, 14.5), (19, 17.5), (5, 17.5)),
                      ((10, 20), (11, 21), (13, 21), (14, 20))),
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
    "chevron": (((9, 5), (15, 12), (9, 19)),),
    "chevron-up": (((6, 15), (12, 9), (18, 15)),),
    "lock": (((6, 21), (6, 10), (18, 10), (18, 21), (6, 21)),
             ((8, 10), (8, 7), (9, 4), (12, 3), (15, 4), (16, 7), (16, 10)),
             ((12, 15), (12, 17))),
    "eye": (((2, 12), (6, 8), (9, 6), (15, 6), (18, 8), (22, 12),
             (18, 16), (15, 18), (9, 18), (6, 16), (2, 12)),),
    "headphones": (((4, 14), (4, 10), (5, 6), (8, 3.5), (12, 3), (16, 3.5), (19, 6), (20, 10), (20, 14)),
                   ((7, 13), (4, 13), (3, 15), (3, 20), (7, 20), (7, 13)),
                   ((17, 13), (20, 13), (21, 15), (21, 20), (17, 20), (17, 13))),
    "keyboard": (((2, 5), (22, 5), (22, 19), (2, 19), (2, 5)),
                 ((6, 9), (7, 9)), ((11, 9), (12, 9)), ((17, 9), (18, 9)),
                 ((6, 12), (7, 12)), ((11, 12), (12, 12)), ((17, 12), (18, 12)), ((7, 16), (17, 16))),
    "mouse": (((6, 8), (7, 4), (10, 2), (14, 2), (17, 4), (18, 8), (18, 16),
              (17, 20), (14, 22), (10, 22), (7, 20), (6, 16), (6, 8)), ((12, 3), (12, 10))),
    "speaker-off": (((3, 9), (7, 9), (12, 5), (12, 19), (7, 15), (3, 15), (3, 9)),
                    ((15.5, 9), (21, 15)), ((15.5, 15), (21, 9))),
    "sliders": (((3, 8), (7, 8)), ((11, 8), (21, 8)), ((3, 16), (13, 16)), ((17, 16), (21, 16))),
}
CIRCLES = {"compass": ((12, 12, 8.5),), "search": ((10.5, 10.5, 6.5),), "brightness": ((12, 12, 4),),
           "wifi": ((12, 20, .5),), "eye": ((12, 12, 2.8),), "sliders": ((9, 8, 2), (15, 16, 2))}
DAYLIGHT_TILE_TINTS = {
    "sky": "#cde7ff", "apricot": "#ffe4b3", "mint": "#bdf3da",
    "lavender": "#eedbff", "aqua": "#baf0f6", "rose": "#ffd6d9",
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
    dock_material = ""
    if not flat:
        light = settings.get("theme") == "daylight"
        dock_material = f"""
        .ml-dock.ml-chrome-glass {{
          background-color: alpha({shade}, {'.30' if light else '.50'});
          background-image: linear-gradient(168deg, alpha(white, .17), transparent 28%, transparent 76%, alpha({glass}, .20)),
                            linear-gradient(113deg, alpha({rim}, .12), transparent 42%, alpha({accent}, .08));
          border-color: alpha({rim}, .74);
          box-shadow: inset 0 1px 2px alpha(white, .91), inset 1px 0 3px alpha(white, .42),
                      inset -1px 0 3px alpha({accent}, .36), inset 0 -2px 3px alpha({rim}, .72);
        }}
        """
        if light:
            dock_material += "\n".join(
                f".ml-dock .ml-chrome-tile.ml-{name} {{ background-color: alpha({color}, .58); }}"
                for name, color in DAYLIGHT_TILE_TINTS.items())
    daylight_chrome = ""
    if not flat and settings.get("theme") == "daylight":
        daylight_chrome = f"""
        .ml-chrome-glass {{
          border-color: alpha(white, .91);
          background-color: alpha(#dce8f8, .66);
          background-image: linear-gradient(131deg, alpha(#e1caed, .21), transparent 49%, alpha(#aee8ed, .25)),
                            linear-gradient(173deg, alpha(white, .22), transparent 23%);
          box-shadow: inset 0 1px 2px alpha(white, .97), inset 0 3px 4px alpha(white, .45),
                      inset 2px 0 5px alpha(#8e76d0, .35), inset -2px 0 4px alpha(#b8f2e7, .64),
                      inset 0 -2px 3px alpha(#fff6c1, .84), inset 0 -5px 7px alpha(#7c6dbc, .19);
        }}
        .ml-top.ml-chrome-glass {{
          background-color: alpha(#d4e4f8, .57); border-radius: 22px; padding: 1px 14px;
        }}
        .ml-workspaces {{ border-radius: 16px; background-color: alpha(#e0e9fa, .38); }}
        .ml-top .ml-workspaces .ml-button:hover {{ background-color: alpha(#faf8ff, .52); }}
        .ml-top .ml-workspaces .ml-button.ml-active {{
          background-color: alpha(#b6baff, .72); border-color: alpha({accent}, .29);
          box-shadow: inset 0 1px alpha(white, .76);
        }}
        .ml-dock-search.ml-button {{
          border-radius: 22px; background-color: alpha(#eaf0fc, .64);
          background-image: linear-gradient(175deg, alpha(white, .55), transparent 55%);
          border-color: alpha(white, .68); box-shadow: inset 0 1px alpha(white, .85), 0 2px 4px alpha(#273962, .19);
        }}
        .ml-dock-search.ml-button:hover {{ background-color: alpha(#e4dfff, .91); border-color: alpha({accent}, .51); }}
        .ml-launcher entry.ml-launcher-control {{
          background-color: alpha(#eeebfd, .58);
          background-image: linear-gradient(150deg, alpha(white, .51), transparent 49%, alpha(#c3eff4, .18));
          border-color: alpha(white, .77);
          box-shadow: inset 0 1px alpha(white, .89), 0 2px 4px alpha(#303863, .20);
        }}
        .ml-launcher .ml-launcher-card.ml-chrome-tile {{
          border-radius: 22px;
          box-shadow: inset 0 1px 2px alpha(white, .98), inset 0 4px 5px alpha(white, .40),
                      inset 2px 0 4px alpha(#8d79ce, .28), inset -2px 0 4px alpha(#a9e3dd, .44),
                      inset 0 -2px 3px alpha(#fff4c1, .84), inset 0 -5px 7px alpha(#7867af, .19),
                      0 3px 6px alpha(#303863, .22);
        }}
        .ml-chrome-tile {{
          background-image: linear-gradient(166deg, alpha(white, .48), transparent 39%, alpha(white, .18)),
                            linear-gradient(132deg, alpha(#eeebfd, .38), transparent 49%, alpha(#e0f6f7, .20));
          border: 1px solid alpha(white, .79); border-radius: 13px;
          box-shadow: inset 0 1px 2px alpha(white, .94), inset 0 3px 3px alpha(white, .40),
                      inset 2px 0 3px alpha(#8d79ce, .28), inset -1px 0 3px alpha(#a9e3dd, .44),
                      inset 0 -2px 3px alpha(#fff4c1, .72), inset 0 -4px 6px alpha(#7867af, .19),
                      0 2px 4px alpha(#303863, .20);
        }}
        .ml-chrome-tile.ml-button:hover {{ border-color: alpha({accent}, .58); }}
        .ml-chrome-tile.ml-button:active, .ml-chrome-tile.ml-button.ml-active {{
          border-color: alpha({accent}, .89);
          box-shadow: inset 0 1px 4px alpha({accent}, .30), inset 0 -1px 2px alpha(white, .82);
        }}
        .ml-quick.ml-chrome-glass, .ml-detail.ml-chrome-glass {{
          background-color: alpha(#dce2fb, .76);
          background-image: linear-gradient(143deg, alpha(#e1caed, .26), transparent 49%, alpha(#aee8ed, .26)),
                            linear-gradient(176deg, alpha(white, .32), transparent 24%);
        }}
        .ml-detail .ml-detail-state-action {{
          background-image: linear-gradient(165deg, alpha(white, .47), transparent 70%);
          border-color: alpha(white, .82);
          box-shadow: inset 0 1px alpha(white, .84), 0 2px 3px alpha(#303863, .16);
        }}
        .ml-detail .ml-detail-state-action.ml-sky {{ background-color: alpha(#d2e7fb, .79); }}
        .ml-detail .ml-detail-state-action.ml-mint {{ background-color: alpha(#d1eff9, .82); }}
        .ml-detail .ml-detail-state-action.ml-apricot {{ background-color: alpha(#f7dfb9, .83); }}
        .ml-detail .ml-detail-state-action.ml-lavender {{ background-color: alpha(#e8d8fa, .84); }}
        .ml-detail .ml-detail-stream {{ background-color: alpha(#eee9fc, .40); border: 1px solid alpha(white, .54); }}
        .ml-detail .ml-detail-app-icon {{ background-color: alpha(#cde7ff, .76); }}
        .ml-quick switch, .ml-detail switch, .ml-notices switch {{
          background-image: none; background-color: alpha({accent}, .22); border-radius: 15px;
        }}
        .ml-quick switch:checked, .ml-detail switch:checked, .ml-notices switch:checked {{ background-color: {accent}; }}
        .ml-quick scale trough, .ml-detail scale trough {{
          border-radius: 6px; min-height: 6px; background-color: alpha({accent}, .25);
        }}
        .ml-quick scale trough highlight, .ml-detail scale trough highlight {{ border-radius: 6px; }}
        .ml-quick scale slider, .ml-detail scale slider {{
          background: #f9f8ff; border: 1px solid alpha(white, .84); border-radius: 50%;
        }}
        .ml-detail entry.ml-detail-control, .ml-detail .ml-detail-device button {{
          background-color: alpha(#eeebfd, .58);
          background-image: linear-gradient(150deg, alpha(white, .51), transparent 49%, alpha(#c3eff4, .18));
          border-color: alpha(white, .77);
          box-shadow: inset 0 1px alpha(white, .89), 0 2px 4px alpha(#303863, .20);
        }}
        """
        daylight_chrome += "\n".join(
            f".ml-chrome-tile.ml-{name} {{ background-color: alpha({color}, .82); }}"
            for name, color in DAYLIGHT_TILE_TINTS.items())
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
        .ml-dock {{ border-radius: 26px; padding: 7px 8px; }}
        .ml-quick {{ border-radius: 26px; padding: 12px; }}
        .ml-detail, .ml-notices, .ml-overview {{ border-radius: 26px; padding: 12px; font-size: 15px; }}
        .ml-detail-heading {{ min-height: 48px; }}
        .ml-detail-heading .ml-heading, .ml-notices .ml-heading {{ font-size: 17px; }}
        .ml-detail .ml-muted, .ml-notices .ml-muted, .ml-overview .ml-muted {{ font-size: 13px; }}
        .ml-detail-tile, .ml-notice-card, .ml-overview-card {{
          padding: 6px 9px; border-radius: 14px; border: 1px solid alpha({rim}, .78);
          background-color: alpha({glass}, .56); background-image: {button_light}; box-shadow: {button_rim};
        }}
        .ml-detail-item {{ min-height: 42px; }}
        .ml-detail-title {{ font-weight: 600; }}
        .ml-detail-level {{ font-size: 13px; }}
        .ml-detail-control, .ml-detail .ml-detail-device button {{
          min-width: 20px; min-height: 38px; padding: 0 9px; border-radius: 12px;
        }}
        .ml-detail switch {{ margin: 0 2px; min-width: 44px; }}
        .ml-detail-stream {{ background-color: alpha({shade}, .28); border-radius: 12px; padding: 2px 6px; }}
        .ml-detail-app-icon {{ background-color: alpha({accent}, .18); min-width: 32px;
                              border-radius: 9px; margin: 3px 0; }}
        .ml-detail-password button.ml-password-reveal {{ min-width: 38px; padding: 0; }}
        .ml-detail-password button.ml-password-reveal:checked {{ background-color: alpha({accent}, .22); }}
        .ml-detail entry.ml-device-filter image {{ color: {accent}; }}
        .ml-overview-card {{ border-radius: 18px; padding: 8px; }}
        .ml-overview-well {{ border-radius: 10px; background: alpha({text}, .07); }}
        .ml-overview-card.ml-current-window {{ border-color: {accent}; }}
        .ml-overview-activate {{ font-weight: 600; }}
        .ml-window-menu {{ border-radius: 16px; }}
        .ml-chrome-glyph, .ml-chrome-tile .ml-vector-icon, .ml-dock-search .ml-vector-icon {{ color: {accent}; }}
        .ml-dock-item.ml-button {{ padding: 2px; }}
        .ml-dock-item label, .ml-dock-search label {{ font-size: 13px; }}
        .ml-quick .ml-heading {{ font-size: 17px; }}
        .ml-quick .ml-muted {{ font-size: 13px; }}
        .ml-quick .ml-chrome-tile {{ min-height: 38px; padding: 0 9px; }}
        .ml-quick .ml-radio-tile, .ml-quick .ml-media-tile {{ min-height: 54px; }}
        .ml-quick button.ml-quick-header {{ min-width: 38px; min-height: 38px; padding: 0; }}
        .ml-quick button.ml-details-link {{
          color: {text}; background: transparent; padding: 0 6px; min-height: 38px;
          border-color: transparent; box-shadow: none;
        }}
        .ml-quick button.ml-details-link:hover {{ background-color: alpha({accent}, .15); }}
        .ml-launcher {{ border-radius: 26px; padding: 15px; font-size: 15px; }}
        .ml-launcher .ml-heading {{ font-size: 17px; }}
        .ml-launcher .ml-muted {{ font-size: 13px; }}
        .ml-launcher label.ml-launcher-placeholder {{ color: {muted}; }}
        .ml-launcher .ml-launcher-control {{
          border-radius: 12px; min-width: 0; min-height: 0; padding: 0 8px;
        }}
        .ml-launcher entry.ml-launcher-control image {{ color: {accent}; }}
        .ml-launcher .ml-launcher-card {{
          border-radius: 22px; padding: 8px 12px; font-weight: 600;
        }}
        .ml-launcher .ml-launcher-card:focus, .ml-launcher .ml-launcher-card:hover {{
          border-color: {accent}; outline-color: {accent};
        }}
        {daylight_chrome}
        {dock_material}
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
    if name not in PATHS and name not in CIRCLES:
        image = Gtk.Image.new_from_icon_name(name, Gtk.IconSize.MENU)
        image.set_pixel_size(size)
        return image
    drawing = mark(Gtk.DrawingArea(), "ml-vector-icon")
    drawing.set_size_request(size, size)

    def draw(widget, cr):
        cr.translate((widget.get_allocated_width() - size) / 2, (widget.get_allocated_height() - size) / 2)
        cr.scale(size / 24, size / 24)
        color = widget.get_style_context().get_color(widget.get_state_flags())
        cr.set_source_rgba(color.red, color.green, color.blue, color.alpha)
        cr.set_line_width(1.7)
        cr.set_line_cap(1)
        cr.set_line_join(1)
        for (start, *points) in PATHS.get(name, ()):
            cr.move_to(*start)
            for point in points:
                cr.line_to(*point)
            cr.stroke()
        for x, y, radius in CIRCLES.get(name, ()):
            cr.arc(x, y, radius, 0, tau)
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
