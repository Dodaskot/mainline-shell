#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Shared GTK surfaces, icons and palette for the desk and its own windows."""

from math import cos, radians, sin, tau

import gi

gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
gi.require_version("GtkLayerShell", "0.1")
from gi.repository import Gdk, GLib, Gtk, GtkLayerShell, Pango

import desktop_material  # Mainline Soft Glass icons and the Mainline Luma face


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
    "workspaces": (((4, 5), (20, 5), (20, 19), (4, 19), (4, 5)), ((8, 12), (16, 12)), ((13, 9), (16, 12), (13, 15))),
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
    "power": (((12, 2.8), (12, 11)), tuple((12 + 8.4 * cos(radians(angle)), 13 + 8.4 * sin(radians(angle)))
                                         for angle in range(-55, 236, 13))),
    "logout": (((14, 4), (19, 4), (19, 20), (14, 20)), ((4, 12), (14.5, 12)), ((10.5, 8), (14.5, 12), (10.5, 16))),
    "wallpaper": (((3, 5), (21, 5), (21, 19), (3, 19), (3, 5)), ((3, 17), (8.5, 11.5), (12.5, 15.5), (15.5, 12.5), (21, 18))),
    "window-new": (((4, 5), (20, 5), (20, 19), (4, 19), (4, 5)), ((4, 8.5), (20, 8.5)),
                   ((12, 11), (12, 17)), ((9, 14), (15, 14))),
    "pin": (((9, 3), (15, 3)), ((10, 3), (10, 9), (7, 13.5), (17, 13.5), (14, 9), (14, 3)), ((12, 13.5), (12, 21))),
    "arrow-up": (((12, 19), (12, 5)), ((6.5, 10.5), (12, 5), (17.5, 10.5))),
    "arrow-down": (((12, 5), (12, 19)), ((6.5, 13.5), (12, 19), (17.5, 13.5))),
    "clock": (((12, 7), (12, 12), (15.5, 14)),),
    "check": (((5, 12.5), (10, 17.5), (19, 7)),),
    "trash": (((4, 7), (20, 7)), ((9, 7), (9, 4), (15, 4), (15, 7)), ((6, 7), (7, 20), (17, 20), (18, 7)),
              ((10, 11), (10, 16)), ((14, 11), (14, 16))),
    "battery": (((3, 7), (19, 7), (19, 17), (3, 17), (3, 7)), ((21, 10), (21, 14))),
    "panel": (((3, 4), (21, 4), (21, 20), (3, 20), (3, 4)), ((3, 8), (21, 8)), ((8, 16.5), (16, 16.5))),
    "plus": (((12, 5), (12, 19)), ((5, 12), (19, 12))),
    "copy": (((8, 8), (20, 8), (20, 20), (8, 20), (8, 8)), ((16, 8), (16, 4), (4, 4), (4, 16), (8, 16))),
    "upload": (((12, 15), (12, 3)), ((7, 8), (12, 3), (17, 8)), ((4, 15), (4, 20), (20, 20), (20, 15))),
    "warning": (((12, 7.5), (12, 13)), ((12, 16.2), (12, 16.6))),
}
CIRCLES = {"compass": ((12, 12, 8.5),), "search": ((10.5, 10.5, 6.5),), "brightness": ((12, 12, 4),),
           "wifi": ((12, 20, .5),), "eye": ((12, 12, 2.8),), "sliders": ((9, 8, 2), (15, 16, 2)),
           "wallpaper": ((16, 9, 1.6),), "clock": ((12, 12, 8.5),), "warning": ((12, 12, 9),)}
DAYLIGHT_TILE_TINTS = {
    "sky": "#cde7ff", "apricot": "#ffe4b3", "mint": "#bdf3da",
    "lavender": "#eedbff", "aqua": "#baf0f6", "rose": "#ffd6d9",
}
# Saturated tones of the same tints: a hovered tile glows in its own colour.
TILE_GLOWS = {
    "sky": "#5f9dff", "apricot": "#ffa940", "mint": "#33c98f",
    "lavender": "#9b72ff", "aqua": "#2fc4dc", "rose": "#ff6f80",
}


# Headings: the renders draw them bold (about 700) and Mainline Luma stops at Semibold, with no
# synthetic bold from Fontconfig. A third of a point of the text's own colour either side widens
# its stems by about 3.5% of a 17 pt heading, as the renderer's round outline (ui/desktop_text.h).
STRONG_TEXT = ".35px 0 currentColor, -.35px 0 currentColor, 0 .25px currentColor"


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


def luminance(color):
    value = Gdk.RGBA()
    if not value.parse(color):
        return 0.0
    return .2126 * value.red + .7152 * value.green + .0722 * value.blue


def tile_faces(light, flat, shade):
    """Pastel bodies of the Recovery tiles: translucent on glass, solid in Minimal."""
    faces = {}
    for name, color in DAYLIGHT_TILE_TINTS.items():
        if light:
            faces[name] = color if flat else f"alpha({color}, .80)"
        else:
            faces[name] = f"mix({shade}, {color}, .15)" if flat else f"alpha(mix({shade}, {color}, .17), .88)"
    return faces


def style(settings):
    """GTK chrome material.

    Glass (Balanced/Maximum): pastel translucent tiles, a light rim and a soft
    contact shadow. Hover makes the body glow from inside; there is no accent
    outline. Running dock items keep a quieter steady glow. Minimal (effects 0)
    uses Material: solid faces, no gradients, glows or shadows, and a flat
    state layer for hover and press.
    """
    text, muted, accent, glass, shade, rim, background = palette(settings)
    desktop_material.set_theme(background)
    desktop_material.set_tint(accent)  # the PC chrome's icons in the accent's hue, as on the renders
    theme = settings.get("theme")
    flat = settings.get("effects") == 0
    light = luminance(text) < .35
    daylight = theme == "daylight"
    motion = settings.get("animation") not in (5, "off")
    red = "#e5484d"
    # Close glows in one even red tint, as the Shell's own windows and the compositor's captions draw it
    # (recovery_ui.c desktop_close_glow, window-decoration.h): a rose body, a red cross, a red light around.
    close_body, close_body_down = ("#ffd7dc", "#ffbfc6") if light else ("#6e2431", "#8a2a38")
    close_ink, close_ink_down = ("#c4192f", "#a00f25") if light else ("#ffdfe3", "#ffdfe3")
    close_glow = "#ff4b5e"
    faces = tile_faces(light, flat, shade)
    selection = f"mix({shade}, {accent}, .36)"
    transition = ("transition: background-color 160ms ease-out, background-image 160ms ease-out, "
                  "box-shadow 200ms ease-out, color 120ms ease-out, -gtk-icon-transform 180ms ease-out;"
                  if motion else "transition: none;")
    # Maximum: the chrome's tiles are lit from where the Shell's glass is (Settings > Light and glass). GTK draws no
    # refraction, so this is the donor's light only: the rim's bright line on the sides that face the light, the
    # contact shadow thrown away from it and longer under a lower light, and a spectral sheen along its path.
    maximum = settings.get("effects") == 2
    edge, cast, cast_strength, sheen, angle, level = "0 1px", "0 1px 3px", 1.0, None, 180.0, 1.0
    if maximum:
        try:
            azimuth = radians(float(settings.get("glass_light", 315)) % 360)
            height = radians(min(75.0, max(15.0, float(settings.get("glass_height", 45)))))
            level = min(1.0, max(0.0, float(settings.get("glass_power", 100)) / 100))
        except (TypeError, ValueError):
            azimuth, height, level = radians(315), radians(45), 1.0
        toward_x, toward_y = sin(azimuth), -cos(azimuth)  # 0 degrees: the light stands up the screen
        throw = 1.0 + 2.2 * cos(height) / max(sin(height), .25)
        edge = f"{-toward_x * 1.4:.2f}px {-toward_y * 1.4:.2f}px"
        cast = f"{-toward_x * throw:.2f}px {-toward_y * throw:.2f}px {3 + throw:.1f}px"
        cast_strength = 1.5
        angle = (azimuth * 360 / tau + 180) % 360
        sheen = (f"linear-gradient({angle:.0f}deg, alpha(white, {.50 * level:.2f}), alpha(#c7c0ff, {.16 * level:.2f}) 24%, "
                 f"alpha(white, 0) 58%, alpha(#b5f0d8, {.14 * level:.2f}) 84%, alpha(#ffe2a8, {.26 * level:.2f}))")
    if flat:
        panel = glass if light else shade
        panel_css = f"background-color: {panel}; background-image: none; border: 1px solid {panel}; box-shadow: none;"
        top_css = panel_css
        dock_css = panel_css
        tile_rim = "transparent"
        tile_light = "none"
        button_face = f"mix({panel}, {text}, .06)"
        rest = running = active = hover = pressed = "none"
        hover_light = f"linear-gradient(alpha({accent}, .12), alpha({accent}, .12))"
        pressed_light = f"linear-gradient(alpha({accent}, .22), alpha({accent}, .22))"
        running_light = f"linear-gradient(alpha({accent}, .06), alpha({accent}, .06))"
        active_light = f"linear-gradient(alpha({accent}, .14), alpha({accent}, .14))"
        top_hover = f"background-color: alpha({accent}, .14); box-shadow: none;"
    else:
        if daylight:
            # The approved popups read lavender-pink over the dark wallpaper, like the windows' glass:
            # a denser, warmer body than the old blue-grey, with a diagonal pastel sheen.
            panel_css = (
                "background-color: alpha(#ebe7fb, .74);"
                "background-image: linear-gradient(135deg, alpha(#f7ebff, .40), alpha(white, .10) 38%, "
                "alpha(#efe6ff, .16) 66%, alpha(#e1f3fb, .30));"
                "border: 1px solid alpha(white, .88);"
                "box-shadow: inset 0 1px 1px alpha(white, .92), inset 0 -1px 1px alpha(white, .32);")
            top_css = (
                "background-color: alpha(#e2e5fb, .52);"
                "background-image: linear-gradient(180deg, alpha(white, .38), alpha(white, .06) 55%, alpha(#efe6ff, .14));"
                "border: 1px solid alpha(white, .90);"
                "box-shadow: inset 0 1px 1px alpha(white, .95), inset 0 -1px 2px alpha(white, .40);")
            # Windows can pass under the dock. A dense, frosted body and tiles
            # with their own pastel faces keep it visibly in front of them.
            dock_css = (
                "background-color: alpha(#e7ecfa, .84);"
                "background-image: linear-gradient(180deg, alpha(white, .42), alpha(white, .08) 40%, alpha(#efe7ff, .20));"
                "border: 1px solid alpha(white, .86);"
                "box-shadow: inset 0 1px 1px alpha(white, .92), inset 0 -1px 1px alpha(white, .30);")
        elif light:
            panel_css = (f"background-color: alpha({glass}, .94);"
                         "background-image: linear-gradient(180deg, alpha(white, .26), alpha(white, 0) 40%);"
                         "border: 1px solid alpha(white, .80); box-shadow: inset 0 1px 1px alpha(white, .85);")
            top_css = panel_css
            dock_css = panel_css
        else:
            panel_css = (f"background-color: alpha({shade}, .93);"
                         f"background-image: linear-gradient(180deg, alpha({glass}, .55), alpha({shade}, 0) 46%);"
                         f"border: 1px solid alpha(mix({rim}, white, .25), .55);"
                         "box-shadow: inset 0 1px 1px alpha(white, .10);")
            top_css = panel_css
            dock_css = (f"background-color: alpha({shade}, .90);"
                        f"background-image: linear-gradient(180deg, alpha({glass}, .40), alpha({shade}, 0) 50%);"
                        f"border: 1px solid alpha(mix({rim}, white, .25), .55);"
                        "box-shadow: inset 0 1px 1px alpha(white, .10);")
        if light:
            tile_rim = "alpha(white, .84)"
            tile_light = sheen or "linear-gradient(180deg, alpha(white, .42), alpha(white, .05) 62%)"
            hover_light = "linear-gradient(180deg, alpha(white, .52), alpha(white, .12) 70%)"
            pressed_light = "linear-gradient(180deg, alpha(white, .18), alpha(white, .06) 70%)"
            running_light = active_light = tile_light
            button_face = f"alpha({glass}, .66)"
            contact = f"{cast} alpha(#2b3566, {.17 * cast_strength:.2f})"
            rest = f"inset {edge} alpha(white, .92), inset 0 0 0 0 alpha(white, 0), {contact}"

            # Running and the focused window light the tile from inside only; the pointer adds the light
            # around it (the owner: an open window glows otherwise than a hovered one, and glows as hovered
            # under the pointer). The dot under the name marks the open window too.
            def glows(tone):
                return (f"inset {edge} alpha(white, .92), inset 0 0 10px 0 alpha({tone}, .30), {contact}",
                        f"inset {edge} alpha(white, .94), inset 0 0 12px 1px alpha({tone}, .46), {contact}",
                        f"inset {edge} alpha(white, .98), inset 0 0 16px 2px alpha({tone}, .40), 0 0 14px 2px alpha({tone}, .55)",
                        f"inset 0 2px 3px alpha({tone}, .34), inset 0 0 10px 1px alpha({tone}, .40), 0 0 6px alpha({tone}, .30)")
            top_hover = ("background-color: alpha(white, .34);"
                         f"box-shadow: inset 0 0 10px 1px alpha(white, .60), 0 0 8px alpha({accent}, .18);")
        else:
            tile_rim = "alpha(white, .13)"
            tile_light = "linear-gradient(180deg, alpha(white, .08), alpha(white, 0) 60%)"
            if sheen:  # a dark ground keeps only a hint of the colours: bright rims there are neon outlines
                tile_light = (f"linear-gradient({angle:.0f}deg, alpha(white, {.16 * level:.2f}), alpha(#9b8cf2, {.06 * level:.2f}) 24%, "
                              f"alpha(white, 0) 58%, alpha(#6fcfae, {.05 * level:.2f}) 84%, alpha(#e6b56a, {.10 * level:.2f}))")
            hover_light = "linear-gradient(180deg, alpha(white, .14), alpha(white, .03) 70%)"
            pressed_light = "linear-gradient(180deg, alpha(black, .10), alpha(black, 0) 70%)"
            running_light = active_light = tile_light
            button_face = f"alpha({glass}, .72)"
            contact = f"{cast} alpha(black, {min(.60, .40 * cast_strength):.2f})"
            rest = f"inset {edge} alpha(white, .10), inset 0 0 0 0 alpha(white, 0), {contact}"

            def glows(tone):
                return (f"inset {edge} alpha(white, .12), inset 0 0 10px 0 alpha({tone}, .20), {contact}",
                        f"inset {edge} alpha(white, .14), inset 0 0 12px 1px alpha({tone}, .34), {contact}",
                        f"inset {edge} alpha(white, .18), inset 0 0 16px 2px alpha({tone}, .34), 0 0 14px 2px alpha({tone}, .50)",
                        f"inset 0 2px 3px alpha(black, .35), inset 0 0 10px 1px alpha({tone}, .30), 0 0 4px alpha({tone}, .20)")
            top_hover = ("background-color: alpha(white, .08);"
                         f"box-shadow: inset 0 0 10px 1px alpha({accent}, .22), 0 0 8px alpha({accent}, .20);")
    if not flat:
        running, active, hover, pressed = glows(accent)
    tone_rules = []
    for name, tone in TILE_GLOWS.items():
        if flat:
            break
        t_running, t_active, t_hover, t_pressed = glows(tone)
        selector = f".ml-chrome-tile.ml-button.ml-{name}"
        tone_rules.append(
            f"{selector}:hover, {selector}.ml-running:hover, {selector}.ml-active:hover {{ box-shadow: {t_hover}; }}\n"
            f"{selector}.ml-running {{ box-shadow: {t_running}; }}\n"
            f"{selector}.ml-active {{ box-shadow: {t_active}; }}\n"
            f"{selector}:active, {selector}:checked {{ box-shadow: {t_pressed}; }}")
    tone_css = "\n".join(tone_rules)
    workspace_on = ("alpha(#b9bcff, .80)" if light and not flat else f"mix({glass}, {accent}, .30)" if flat
                    else f"alpha({accent}, .34)")
    primary_text = "white" if luminance(accent) < .55 else text
    tints = "\n".join(f".ml-chrome-tile.ml-{name}, .ml-tint.ml-{name} {{ background-color: {face}; }}"
                      for name, face in faces.items())
    provider = Gtk.CssProvider()
    provider.load_from_data(f"""
        window.mainline-layer {{ background: transparent; }}
        .ml-top, .ml-handle, .ml-glass, .ml-caption {{
          color: {text}; border: 1px solid alpha({rim}, .95);
          background-color: alpha({shade}, .92); background-image: none; box-shadow: none;
        }}
        .ml-glass, .ml-chrome-glass {{ {panel_css} }}
        .ml-top.ml-chrome-glass {{ {top_css} }}
        .ml-dock.ml-chrome-glass {{ {dock_css} }}
        .ml-top {{ border-radius: 22px; padding: 1px 12px; font-size: 15px; }}
        .ml-top .ml-clock {{ font-size: 15px; }}
        .ml-handle {{ border-radius: 13px; padding: 0; {dock_css} }}
        .ml-grip {{ background-color: alpha({text}, .55); min-height: 4px; border-radius: 2px; }}
        .ml-glass {{ border-radius: 22px; padding: 12px; }}

        tooltip, tooltip.background {{
          color: {text}; background-color: {glass if light else shade}; background-image: none;
          border: 1px solid alpha({rim if not light else '#ffffff'}, .80); border-radius: 10px; box-shadow: none;
          padding: 3px 6px; text-shadow: none;
        }}
        tooltip *, tooltip label {{ color: {text}; text-shadow: none; }}
        menu, .menu, .context-menu, popover {{
          color: {text}; background-color: {glass if light else shade}; background-image: none;
          border: 1px solid alpha({rim if not light else '#ffffff'}, .85); border-radius: 12px; padding: 5px;
          box-shadow: none;
        }}
        menuitem {{ color: inherit; border-radius: 8px; padding: 6px 10px; min-height: 22px; {transition} }}
        menuitem:hover, menuitem:focus {{ color: {text}; background-color: alpha({accent}, .16);
          box-shadow: inset 0 0 10px alpha({accent}, .14); }}
        menu separator {{ background: alpha({text}, .10); min-height: 1px; margin: 4px 6px; }}

        .ml-glass combobox button, .ml-glass spinbutton {{
          color: {text}; border: 1px solid {tile_rim}; border-radius: 12px;
          background-color: {button_face}; background-image: {tile_light}; box-shadow: {rest};
          text-shadow: none; -gtk-icon-shadow: none; {transition}
        }}
        .ml-glass combobox button:hover, .ml-glass spinbutton:hover {{
          background-image: {hover_light}; box-shadow: {hover};
        }}
        .ml-glass entry, .ml-glass spinbutton entry, .ml-glass spinbutton button {{
          color: {text}; background-color: transparent; background-image: none;
          outline-color: {accent}; border-color: transparent; box-shadow: none; text-shadow: none;
        }}
        .ml-glass spinbutton button {{ border-radius: 10px; min-width: 26px; padding: 0 2px; }}
        .ml-glass spinbutton button:hover {{ background-color: alpha({accent}, .14); }}
        .ml-glass entry {{
          background-color: {button_face}; border: 1px solid {tile_rim}; border-radius: 12px;
          box-shadow: {rest}; {transition}
        }}
        .ml-glass entry:focus {{ box-shadow: {active}; }}
        .ml-glass entry selection {{ color: {text}; background-color: {selection}; }}
        .ml-glass checkbutton {{ color: {text}; }}
        .ml-glass checkbutton check {{
          color: {primary_text}; background-color: {button_face}; background-image: none;
          border: 1px solid mix({rim}, {text}, .28); border-radius: 5px;
          box-shadow: none; -gtk-icon-shadow: none; min-width: 16px; min-height: 16px;
        }}
        .ml-glass checkbutton check:checked, .ml-glass checkbutton check:indeterminate {{
          background-color: {accent}; background-image: none; border-color: {accent};
        }}
        .ml-glass checkbutton:hover check {{ box-shadow: 0 0 6px alpha({accent}, .35); }}
        .ml-glass checkbutton:focus {{ outline: 2px solid alpha({accent}, .80); outline-offset: 1px; }}
        .ml-glass checkbutton:disabled {{ opacity: .50; }}

        .ml-caption {{ border-radius: 13px 13px 0 0; min-height: 34px; padding: 2px 6px; }}
        .ml-top label, .ml-glass label, .ml-caption label {{ color: inherit; }}
        .ml-top .ml-accent, .ml-glass .ml-accent, .ml-caption .ml-accent {{ color: {accent}; }}
        .ml-top .ml-muted, .ml-glass .ml-muted, .ml-caption .ml-muted {{ color: {muted}; }}
        .ml-heading {{ font-weight: bold; font-size: 1.16em;
          text-shadow: {STRONG_TEXT}; }}
        .ml-clock {{ font-weight: 600; }}
        .ml-compact {{ font-size: .9em; }}
        .ml-large {{ font-size: 1.1em; }}

        .ml-button {{ color: {text}; padding: 3px 9px; min-height: 0; min-width: 0;
          border: 1px solid {tile_rim}; border-radius: 12px;
          background-color: {button_face}; background-image: {tile_light}; box-shadow: {rest};
          text-shadow: none; -gtk-icon-shadow: none; outline-color: transparent; {transition} }}
        .ml-button:hover {{ background-image: {hover_light}; box-shadow: {hover}; }}
        .ml-button:active, .ml-button:checked {{ background-image: {pressed_light}; box-shadow: {pressed}; }}
        .ml-button.ml-active {{ background-image: {active_light}; box-shadow: {active}; }}
        .ml-button.ml-active:hover {{ background-image: {hover_light}; box-shadow: {hover}; }}
        .ml-button:focus {{ outline-color: alpha({accent}, .85); outline-style: solid; outline-width: 2px;
          outline-offset: -2px; }}
        .ml-button:disabled {{ opacity: .50; box-shadow: {rest}; background-image: {tile_light}; }}
        .ml-button.ml-primary {{ color: {primary_text}; background-color: {accent};
          background-image: {'none' if flat else 'linear-gradient(180deg, alpha(white, .26), alpha(white, 0) 70%)'};
          border-color: {'transparent' if flat else 'alpha(white, .55)'}; }}
        .ml-button.ml-primary label, .ml-button.ml-primary .ml-vector-icon {{ color: {primary_text}; }}
        .ml-button.ml-primary:hover {{ background-color: mix({accent}, white, .12);
          box-shadow: {'none' if flat else f'inset 0 1px alpha(white, .40), inset 0 0 12px 1px alpha(white, .30), 0 0 12px 1px alpha({accent}, .40)'}; }}
        .ml-button.ml-close:hover, .ml-button.ml-close:active,
        .ml-caption .ml-caption-button.ml-close:hover, .ml-caption .ml-caption-button.ml-close:active {{
          color: {close_ink}; background-color: {close_body}; background-image: none;
          border-color: {'transparent' if flat else 'alpha(white, .45)'};
          box-shadow: {'none' if flat else f'inset 0 1px alpha(white, .30), inset 0 0 0 0 alpha(white, 0), 0 0 10px alpha({close_glow}, .55)'};
        }}
        .ml-button.ml-close:active, .ml-caption .ml-caption-button.ml-close:active {{
          color: {close_ink_down}; background-color: {close_body_down}; }}
        .ml-button.ml-close:hover .ml-vector-icon, .ml-caption-button.ml-close:hover .ml-vector-icon {{ color: {close_ink}; }}
        .ml-button.ml-close:active .ml-vector-icon, .ml-caption-button.ml-close:active .ml-vector-icon {{ color: {close_ink_down}; }}

        .ml-top .ml-button {{ background: transparent; border-color: transparent; box-shadow: none; border-radius: 14px; }}
        .ml-top .ml-button:hover {{ {top_hover} }}
        .ml-top .ml-button:active {{ background-color: alpha({accent}, .20); }}
        .ml-workspaces {{ border-radius: 16px; background-color: {'transparent' if flat else 'alpha(white, .26)' if light else 'alpha(white, .05)'}; }}
        .ml-top .ml-workspaces .ml-button {{ min-width: 24px; min-height: 26px; padding: 0 9px; }}
        .ml-dock-separator {{ background-color: alpha({text}, .12); min-width: 1px; margin: 12px 2px; }}
        .ml-top .ml-workspaces .ml-button.ml-active {{ background-color: {workspace_on};
          background-image: {'none' if flat or not light else 'linear-gradient(180deg, alpha(white, .45), alpha(white, 0) 70%)'};
          box-shadow: {'none' if flat else 'inset 0 1px alpha(white, .85), inset 0 0 8px alpha(white, .35), 0 1px 3px alpha(#3c3a8c, .20)' if light else f'inset 0 0 8px alpha({accent}, .30)'}; }}
        .ml-top .ml-power {{ color: {text}; }}

        .ml-caption .ml-caption-button {{ min-width: 32px; min-height: 28px; padding: 1px 5px;
          border-radius: 9px; color: {text}; }}

        .ml-chrome-tile, .ml-detail-tile, .ml-notice-card, .ml-overview-card {{
          border: 1px solid {tile_rim}; border-radius: 14px;
          background-image: {tile_light}; box-shadow: {rest}; {transition}
        }}
        .ml-detail-tile, .ml-notice-card, .ml-overview-card {{ padding: 6px 10px; background-color: {button_face}; }}
        .ml-chrome-tile.ml-button:hover {{ background-image: {hover_light}; box-shadow: {hover}; }}
        .ml-chrome-tile.ml-button:active, .ml-chrome-tile.ml-button:checked {{ background-image: {pressed_light}; box-shadow: {pressed}; }}
        .ml-chrome-tile.ml-button.ml-running {{ background-image: {running_light}; box-shadow: {running}; }}
        .ml-chrome-tile.ml-button.ml-active {{ background-image: {active_light}; box-shadow: {active}; }}
        .ml-chrome-tile.ml-button.ml-running:hover, .ml-chrome-tile.ml-button.ml-active:hover {{
          background-image: {hover_light}; box-shadow: {hover}; }}
        .ml-chrome-tile.ml-button.ml-running:active, .ml-chrome-tile.ml-button.ml-active:active {{
          background-image: {pressed_light}; box-shadow: {pressed}; }}
        {tints}
        {tone_css}

        .ml-dot {{ min-width: 4px; min-height: 4px; border-radius: 3px; margin: 0 1px; background-color: transparent; {transition} }}
        .ml-dot.ml-running {{ background-color: alpha({accent}, .55); min-width: 5px; }}
        .ml-dot.ml-active {{ background-color: {accent}; min-width: 14px; }}
        .ml-dock-item image {{ -gtk-icon-transform: none; }}
        .ml-dock-item:hover image {{ -gtk-icon-transform: {'none' if not motion else 'translate(0, -2px) scale(1.08)'}; }}
        .ml-dock-item:active image {{ -gtk-icon-transform: {'none' if not motion else 'scale(.94)'}; }}

        .ml-displays, .ml-entry {{ color: {text}; }}
        .ml-glass treeview {{ color: {text}; background: transparent; }}
        .ml-glass treeview header button {{
          color: {text}; background-color: transparent; background-image: none;
          border-color: transparent; box-shadow: none; text-shadow: none;
        }}
        .ml-glass list {{ color: {text}; background: transparent; }}
        .ml-glass row:selected {{ background: alpha({accent}, .18); color: {text}; }}
        .ml-glass row:focus {{ outline-color: {accent}; }}
        .ml-glass trough highlight, .ml-glass switch:checked {{ background-color: {accent}; }}
        .ml-scroll, .ml-scroll viewport {{ background-color: transparent; }}
        .ml-scroll scrollbar {{ background: transparent; border: none; }}
        .ml-scroll scrollbar slider {{ background-color: alpha({text}, .28); border-radius: 4px; min-width: 4px; }}
        window.ml-window, .ml-window decoration {{ background: {background}; color: {text}; }}

        .ml-dock {{ border-radius: 26px; padding: 1px 10px; }}
        /* Room inside the scroller for the items' hover and running glow, which it would clip square. */
        .ml-dock-flow {{ margin: 12px 20px; }}
        .ml-quick {{ border-radius: 26px; padding: 12px; }}
        .ml-detail, .ml-notices, .ml-overview, .ml-power-sheet, .ml-editor {{ border-radius: 26px; padding: 12px; font-size: 15px; }}
        .ml-context {{ border-radius: 16px; padding: 6px; font-size: 15px; }}
        .ml-context .ml-context-item {{ background-color: transparent; background-image: none; border-color: transparent;
          box-shadow: none; padding: 0 10px; min-height: 36px; border-radius: 10px; }}
        .ml-context .ml-context-item:hover {{ background-color: alpha({accent}, .14);
          box-shadow: {'none' if flat else f'inset 0 0 12px alpha({accent}, .14)'}; }}
        .ml-context .ml-context-item.ml-danger:hover {{ background-color: alpha({red}, .16); }}
        .ml-context .ml-context-title {{ color: {muted}; font-size: 13px; padding: 4px 10px 2px 10px; }}
        .ml-context-separator {{ background-color: alpha({text}, .10); min-height: 1px; margin: 4px 8px; }}
        .ml-detail-heading {{ min-height: 48px; }}
        .ml-detail-heading .ml-heading, .ml-notices .ml-heading, .ml-power-sheet .ml-heading, .ml-editor .ml-heading {{ font-size: 17px; }}
        .ml-detail .ml-muted, .ml-notices .ml-muted, .ml-overview .ml-muted, .ml-power-sheet .ml-muted, .ml-editor .ml-muted {{ font-size: 13px; }}
        .ml-detail-item {{ min-height: 42px; }}
        .ml-detail-title {{ font-weight: 600; }}
        .ml-detail-level {{ font-size: 13px; }}
        .ml-detail-control, .ml-detail .ml-detail-device button {{
          min-width: 20px; min-height: 38px; padding: 0 10px; border-radius: 12px;
        }}
        .ml-detail switch {{ margin: 0 2px; min-width: 44px; }}
        .ml-detail-stream {{ background-color: alpha({text}, .05); border-radius: 12px; padding: 2px 6px; }}
        .ml-detail-app-icon {{ background-color: {faces['sky']}; min-width: 32px; border-radius: 10px; margin: 3px 0; }}
        .ml-detail-password button.ml-password-reveal {{ min-width: 38px; padding: 0; }}
        .ml-detail entry.ml-device-filter image {{ color: {accent}; }}
        .ml-quick switch, .ml-detail switch, .ml-notices switch {{
          background-image: none; background-color: alpha({accent}, .22); border-radius: 15px; border-color: transparent;
        }}
        .ml-quick switch:checked, .ml-detail switch:checked, .ml-notices switch:checked {{ background-color: {accent}; }}
        .ml-quick switch slider, .ml-detail switch slider, .ml-notices switch slider {{
          background-color: #fbfaff; background-image: none; border-radius: 50%; border-color: alpha(white, .8);
          box-shadow: {'none' if flat else '0 1px 2px alpha(black, .22)'};
        }}
        .ml-quick scale trough, .ml-detail scale trough {{
          border-radius: 6px; min-height: 6px; background-color: alpha({accent}, .22); border: none;
        }}
        .ml-quick scale trough highlight, .ml-detail scale trough highlight {{ border-radius: 6px; background-color: {accent}; }}
        .ml-quick scale slider, .ml-detail scale slider {{
          background: #fbfaff; border: 1px solid alpha(white, .84); border-radius: 50%; min-width: 18px; min-height: 18px;
          box-shadow: {'none' if flat else '0 1px 3px alpha(black, .25)'};
        }}
        .ml-overview-card {{ border-radius: 18px; padding: 8px; }}
        .ml-overview-card .ml-detail-control {{ min-height: 32px; min-width: 32px; padding: 0 6px; border-radius: 16px; }}
        .ml-overview-well {{ border-radius: 12px; background-color: alpha(white, {'.0' if flat else '.34' if light else '.05'});
          border: 1px solid alpha(white, {'.0' if flat or not light else '.60'}); }}
        .ml-button.ml-flat {{ background-color: transparent; background-image: none; border-color: transparent; box-shadow: none; }}
        .ml-button.ml-flat:hover {{ background-color: alpha(white, {'.0' if flat else '.30' if light else '.06'});
          box-shadow: {'none' if flat else f'inset 0 0 10px alpha({accent}, .14)'}; }}
        .ml-overview-card.ml-current-window {{ box-shadow: {active}; }}
        .ml-overview-activate {{ font-weight: 600; }}
        .ml-window-menu {{ border-radius: 16px; }}
        .ml-chrome-glyph, .ml-chrome-tile .ml-vector-icon, .ml-dock-search .ml-vector-icon,
        .ml-context .ml-vector-icon, .ml-power-sheet .ml-vector-icon {{ color: {accent}; }}
        /* Close is a dark cross at rest everywhere, as on the renders; it turns red only in its hover glow. */
        .ml-close:not(:hover):not(:active) .ml-vector-icon {{ color: {text}; }}
        .ml-dock-item.ml-button {{ padding: 2px; border-radius: 16px; }}
        .ml-dock-item label, .ml-dock-search label {{ font-size: 13px; }}
        .ml-dock-search.ml-button {{ border-radius: 22px; padding: 0 14px; }}
        .ml-quick .ml-heading {{ font-size: 17px; }}
        .ml-quick .ml-muted {{ font-size: 13px; }}
        .ml-quick .ml-chrome-tile {{ min-height: 40px; padding: 0 10px; }}
        .ml-quick .ml-radio-tile, .ml-quick .ml-media-tile {{ min-height: 56px; }}
        .ml-quick button.ml-quick-header, .ml-header-action {{ min-width: 40px; min-height: 40px; padding: 0; }}
        .ml-quick button.ml-details-link {{
          color: {text}; background: transparent; padding: 0 6px; min-height: 40px;
          border-color: transparent; box-shadow: none;
        }}
        .ml-quick button.ml-details-link:hover {{ background-color: alpha(white, {'.0' if flat else '.20' if light else '.06'});
          box-shadow: none; }}
        .ml-power-row.ml-button {{ min-height: 48px; padding: 0 14px; border-radius: 16px; }}
        .ml-power-confirm {{ padding: 8px 12px; border-radius: 16px; }}
        .ml-launcher {{ border-radius: 26px; padding: 15px; font-size: 15px; }}
        .ml-launcher .ml-heading {{ font-size: 17px; }}
        .ml-launcher .ml-muted {{ font-size: 13px; }}
        .ml-launcher label.ml-launcher-placeholder {{ color: {muted}; }}
        .ml-launcher .ml-launcher-control {{ border-radius: 12px; min-width: 0; min-height: 0; padding: 0 8px; }}
        .ml-launcher entry.ml-launcher-control {{ border-radius: 20px; padding: 0 12px; }}
        .ml-launcher entry.ml-launcher-control image {{ color: {accent}; }}
        .ml-launcher .ml-launcher-card {{ border-radius: 20px; padding: 8px 12px; font-weight: 600; }}
        .ml-launcher .ml-launcher-card:focus {{ outline-color: alpha({accent}, .85); }}
        .ml-launcher-grid flowboxchild {{ padding: 0; }}
        .ml-launcher button.ml-page-dot {{ min-width: 8px; min-height: 8px; padding: 0; margin: 0; border: none;
                                          border-radius: 4px; box-shadow: none; background-image: none;
                                          background-color: alpha({muted}, .38); }}
        .ml-launcher button.ml-page-dot.ml-active {{ background-color: {accent}; }}
        .ml-editor-section {{ font-weight: 600; font-size: 15px; margin-top: 4px; }}
        .ml-segment {{ border-radius: 12px; background-color: alpha({text}, .06); padding: 2px; }}
        .ml-segment .ml-button {{ background-color: transparent; background-image: none; border-color: transparent;
          box-shadow: none; padding: 0 10px; min-height: 30px; border-radius: 10px; font-size: 13px; }}
        .ml-segment .ml-button:hover {{ background-color: alpha(white, {'.0' if flat else '.40' if light else '.08'});
          box-shadow: {'none' if flat else f'inset 0 0 8px alpha({accent}, .16)'}; }}
        .ml-segment .ml-button:checked {{ background-color: {workspace_on}; box-shadow: none; }}
        .ml-module-row {{ min-height: 44px; padding: 0 6px 0 10px; }}
        .ml-module-row .ml-header-action {{ min-width: 32px; min-height: 32px; }}
        /* Keyboard shortcuts (render 19): pill tabs, the chosen one apricot; glass cards; text fields on glass. */
        .ml-tabs .ml-tab {{ border-radius: 17px; padding: 0 20px; min-height: 34px; font-weight: 600; }}
        .ml-tabs .ml-tab:checked {{ background-color: {faces['apricot']};
          background-image: {'none' if flat else active_light};
          box-shadow: {'none' if flat else f"inset 0 1px alpha(white, {'.92' if light else '.14'}), inset 0 0 10px 1px alpha({TILE_GLOWS['apricot']}, .40), 0 0 8px alpha({TILE_GLOWS['apricot']}, .30)"}; }}
        .ml-shortcut-card {{ padding: 10px 12px; border-radius: 18px; }}
        .ml-card-title {{ font-weight: bold; font-size: 16px; text-shadow: {STRONG_TEXT}; }}
        .ml-shortcut-header {{ padding: 0 6px; }}
        .ml-glass entry.ml-invalid {{ border-color: {red}; box-shadow: 0 0 6px alpha({red}, .45); }}
        .ml-glass textview, .ml-glass textview text {{ color: {text}; background-color: transparent; }}
        .ml-glass textview text selection {{ color: {text}; background-color: {selection}; }}
        .ml-chrome-tile .ml-vector-icon.ml-shortcut-warning {{ color: {'#b86a00' if light else '#f5b04a'}; }}
        {desktop_material.css()}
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
        glass = desktop_material.themed_icon(name, size, mark)
        if glass is not None:
            return glass
        image = Gtk.Image.new_from_icon_name(name, Gtk.IconSize.MENU)
        image.set_pixel_size(size)
        return image
    drawing = mark(Gtk.DrawingArea(), "ml-vector-icon")
    drawing.set_size_request(size, size)
    desktop_material.attach(drawing, name, size)  # before the vector, which it can replace

    def draw(widget, cr):
        width, height = widget.get_allocated_width(), widget.get_allocated_height()
        # GlyphMotion eases these for a hovered or pressed dock item.
        lift, press = getattr(widget, "lift", 0.0), getattr(widget, "press", 0.0)
        if lift or press:
            zoom = 1 + .10 * lift - .07 * press
            cr.translate(width / 2, height / 2 - 2.0 * lift + .8 * press)
            cr.scale(zoom, zoom)
            cr.translate(-width / 2, -height / 2)
        cr.translate((width - size) / 2, (height - size) / 2)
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


class GlyphMotion:
    """Lift a dock glyph on hover and press it in on click, easing both states.

    The glyph keeps its allocation, so neighbouring items never move. With
    reduced motion the final state is applied at once.
    """

    def __init__(self, widget, glyph, enabled):
        self.glyph = glyph
        self.enabled = enabled
        self.values = [0.0, 0.0]
        self.targets = [0.0, 0.0]
        self.tick = 0
        self.last = None
        widget.connect("state-flags-changed", self.changed)

    def changed(self, widget, _previous):
        flags = widget.get_state_flags()
        self.targets = [float(bool(flags & Gtk.StateFlags.PRELIGHT)), float(bool(flags & Gtk.StateFlags.ACTIVE))]
        if not self.enabled():
            if self.tick:
                self.glyph.remove_tick_callback(self.tick)
                self.tick = 0
            self.values = list(self.targets)
            self.apply()
        elif not self.tick and self.values != self.targets:
            self.last = None
            self.tick = self.glyph.add_tick_callback(self.step)

    def step(self, _glyph, clock):
        now = clock.get_frame_time() / 1e6
        elapsed = .016 if self.last is None else min(.05, max(0.0, now - self.last))
        self.last = now
        settled = True
        for index, seconds in ((0, .16), (1, .08)):
            delta = self.targets[index] - self.values[index]
            step = elapsed / seconds
            if abs(delta) <= step:
                self.values[index] = self.targets[index]
            else:
                self.values[index] += step if delta > 0 else -step
                settled = False
        self.apply()
        if settled:
            self.tick = 0
            return GLib.SOURCE_REMOVE
        return GLib.SOURCE_CONTINUE

    def apply(self):
        hover, press = self.values
        self.glyph.lift = hover * hover * (3 - 2 * hover)
        self.glyph.press = press
        self.glyph.queue_draw()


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
    if symbol and not show_label:
        # A visible caption already names the control. Only icon buttons need a tooltip.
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
