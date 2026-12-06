#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Mainline Soft Glass icons and the Mainline Luma face for the GTK chrome.

The pack lives in ``materials/`` beside the Shell's library (or in
``ui/materials`` of a source tree). Icons are painted from the PNG of the exact
device size; a missing size keeps the existing vector or theme icon. The face
is registered with Fontconfig for this process only. ``MAINLINE_MATERIAL_ASSETS``
names another pack, and ``off`` keeps the previous vectors and system face.
"""

import ctypes
import json
import os
from pathlib import Path

import gi

gi.require_version("Gtk", "3.0")
from gi.repository import Gdk, GdkPixbuf, GLib, Gtk  # noqa: E402

try:
    import cairo
except ImportError:  # pragma: no cover - PyGObject's GTK drawing needs pycairo
    cairo = None

FAMILY = "Mainline Luma"
FONT_FILES = ("MainlineLuma-Regular.ttf", "MainlineLuma-Semibold.ttf")
# Chrome glyph names drawn by desktop_widgets.icon() that are not GTK records of
# the pack; their own pack artwork has the same meaning.
CHROME_NAMES = {"arrow-up": "arrow-up", "arrow-down": "arrow-down", "check": "check", "clock": "clock",
                "trash": "trash", "power": "power", "logout": "logout", "wallpaper": "image", "plus": "plus"}
# Brand and application identities keep their own artwork.
OWN_IDENTITIES = ("shortcut-", "greeter-", "mainline-shell-logo")


def _root(use_override=True):
    forced = os.environ.get("MAINLINE_MATERIAL_ASSETS") if use_override else None
    if forced:
        path = Path(forced)
        return path if path.is_absolute() and path.is_dir() else None
    here = Path(__file__).resolve().parent
    candidates = [Path(os.environ["MAINLINE_SHELL_LIBDIR"]) / "materials"] if os.environ.get("MAINLINE_SHELL_LIBDIR") else []
    candidates += [here / "materials", here.parents[1] / "ui" / "materials", Path("/usr/lib/mainline-shell/materials")]
    return next((path for path in candidates if path.is_absolute() and path.is_dir()), None)


ROOT = _root()
BUNDLED_ROOT = _root(use_override=False)
LIGHT = True
TRACE = os.environ.get("MAINLINE_MATERIAL_TRACE") if os.environ.get("MAINLINE_MATERIAL_TRACE", "").startswith("/") else None


def _aliases():
    """GTK names -> pack artwork, from the reviewed manifest."""
    table = {}
    try:  # the installed subset, or a full pack's own layout
        path = ROOT / "icon-manifest.json"
        manifest = json.loads((path if path.is_file() else ROOT / "icons" / "icon-manifest.json").read_text())
    except (OSError, TypeError, ValueError):
        return table
    for entry in manifest.get("icons", ()):
        name = entry.get("name", "")
        if name.startswith(OWN_IDENTITIES):
            continue
        if entry.get("category") == "gtk":
            for gtk_name in entry.get("gtk_names", ()):
                table[gtk_name] = name
    for lookup, name in manifest.get("theme_aliases", {}).items():
        if not name.startswith(OWN_IDENTITIES):
            table[lookup] = name
    table.update(CHROME_NAMES)
    return table


ALIASES = _aliases() if ROOT else {}
# On light themes the glass is drawn deepened, channel^1.6 (alpha, highlights and shapes kept):
# the pack's compact glass measured 2.0-2.2:1 on Daylight's top panel, the deepened 3.2:1.
DEEPEN = bytes(round(255 * (value / 255) ** 1.6) for value in range(256)) \
    if os.environ.get("MAINLINE_MATERIAL_DEEPEN") != "0" else None
# The PC chrome tints the glass (2026-12-04, the PC renders 00-24 and their DESIGN-NOTES: «consistent
# violet outline» icons): each pixel keeps the pack's alpha and glass shading, its light over the
# artwork's mean light, on the theme accent's hue; darker glass shades the accent, highlights lift
# it up to 60% towards white. The renderer and the compositor's captions do the same. The phone's
# session (its navigation and its Terminal) keeps the pack's colours; MAINLINE_MATERIAL_TINT=0 too.
TINT = None
_surfaces = {}
_sizes = {}


def set_tint(color):
    """Draw the glass in COLOR's hue ('#rrggbb'), or the pack's colours for None."""
    global TINT
    tint = None
    if color and os.environ.get("MAINLINE_MATERIAL_TINT") != "0" and \
            os.environ.get("MAINLINE_SHELL_SESSION_PROFILE") != "mobile":
        value = color.lstrip("#")
        try:
            tint = tuple(int(value[index:index + 2], 16) for index in (0, 2, 4))
        except ValueError:
            tint = None
    TINT = tint


def _tinted(surface, tint):
    surface.flush()
    data = surface.get_data()
    pixels = bytearray(data)
    lights = []
    for index in range(0, len(pixels), 4):  # premultiplied BGRA
        alpha = pixels[index + 3]
        if alpha >= 128:
            blue, green, red = (pixels[index + channel] * 255 // alpha for channel in range(3))
            lights.append((red * 54 + green * 183 + blue * 19) >> 8)
    mean = max(1, sum(lights) // len(lights)) if lights else 128
    hue = (tint[2], tint[1], tint[0])
    for index in range(0, len(pixels), 4):
        alpha = pixels[index + 3]
        if not alpha:
            continue
        blue, green, red = (min(255, pixels[index + channel] * 255 // alpha) for channel in range(3))
        light = (red * 54 + green * 183 + blue * 19) >> 8
        lift = min(255, (light - mean) * 255 * 3 // (mean * 2)) * 60 // 100 if light > mean else 0
        for channel in range(3):
            value = hue[channel] * light // mean if light <= mean else hue[channel] + (255 - hue[channel]) * lift // 255
            pixels[index + channel] = value * alpha // 255
    data[:] = pixels
    surface.mark_dirty()
    return surface


def fit(pixels, compact):
    """The largest shipped size that fills 90% of PIXELS, never scaled, or 0."""
    if compact not in _sizes:
        folder = ROOT / "icons" / ("compact/png" if compact else "png")
        try:
            _sizes[compact] = {int(entry.name) for entry in folder.iterdir() if entry.name.isdigit()}
        except OSError:
            _sizes[compact] = set()
    return max((size for size in _sizes[compact] if size <= pixels and size * 10 >= pixels * 9), default=0)


def register_fonts():
    """Add Mainline Luma to this process's Fontconfig, before Pango lays out text."""
    if not ROOT:
        return False
    try:
        fontconfig = ctypes.CDLL("libfontconfig.so.1")
    except OSError:
        return False
    fontconfig.FcConfigAppFontAddFile.argtypes = (ctypes.c_void_p, ctypes.c_char_p)
    fontconfig.FcConfigAppFontAddFile.restype = ctypes.c_int
    added = False
    for name in FONT_FILES:
        path = ROOT / "fonts" / name
        if path.is_file() and path.stat().st_size < 16 << 20:
            added = bool(fontconfig.FcConfigAppFontAddFile(None, os.fsencode(path))) or added
    if added:
        try:
            gi.require_version("PangoCairo", "1.0")
            gi.require_version("PangoFc", "1.0")
            from gi.repository import PangoCairo, PangoFc
            font_map = PangoCairo.FontMap.get_default()
            if isinstance(font_map, PangoFc.FontMap):
                font_map.config_changed()
        except (ImportError, ValueError):
            pass
    return added


FONT = register_fonts()


# Luma's Regular draws 14-17% less ink than the Adwaita Sans Regular it replaces and its
# Semibold matches it (measured), so the Semibold is the base weight, as in the renderer;
# Regular and Semibold have the same advances, so layout does not move.
WEIGHT = 600


def css():
    """The chrome's face, with the system faces after it; terminals stay monospace."""
    if not FONT:
        return ""
    return (f'window.mainline-layer, window.ml-window, menu, popover, tooltip '
            f'{{ font-family: "{FAMILY}", "Adwaita Sans", Cantarell, sans-serif; font-weight: {WEIGHT}; }}\n'
            "vte-terminal { font-family: monospace; font-weight: normal; }\n")


def family_css(selector):
    """The Luma family for SELECTOR, for GTK windows outside the chrome's classes."""
    return (f'{selector} {{ font-family: "{FAMILY}", "Adwaita Sans", Cantarell, sans-serif; '
            f'font-weight: {WEIGHT}; }}\n') if FONT else ""


def set_light(light):
    global LIGHT
    LIGHT = bool(light)


def set_theme(background):
    """Light themes take the compact glass at every size (it keeps 3:1 on pale glass)."""
    global LIGHT
    color = background.lstrip("#")
    try:
        red, green, blue = (int(color[index:index + 2], 16) for index in (0, 2, 4))
    except ValueError:
        return
    LIGHT = (red * 299 + green * 587 + blue * 114) / 1000 > 140


def asset(name):
    return ALIASES.get(name) if ROOT else None


def _deepened(surface):
    surface.flush()
    data = surface.get_data()
    pixels = bytearray(data)
    for index in range(0, len(pixels), 4):  # premultiplied BGRA
        alpha = pixels[index + 3]
        if alpha:
            for channel in range(index, index + 3):
                pixels[channel] = DEEPEN[min(255, pixels[channel] * 255 // alpha)] * alpha // 255
    data[:] = pixels
    surface.mark_dirty()
    return surface


def _surface(name, pixels, compact):
    tint = TINT
    deepen = bool(LIGHT and DEEPEN) and not tint
    key = (name, pixels, compact, deepen, tint)
    if key not in _surfaces:
        path = ROOT / "icons" / ("compact/png" if compact else "png") / str(pixels) / f"{name}.png"
        surface = None
        if cairo and path.is_file() and path.stat().st_size < 4 << 20:
            try:
                surface = cairo.ImageSurface.create_from_png(str(path))
                if surface.get_width() != pixels or surface.get_height() != pixels:
                    surface = None
                elif tint and surface.get_format() == cairo.FORMAT_ARGB32:
                    surface = _tinted(surface, tint)
                elif deepen and surface.get_format() == cairo.FORMAT_ARGB32:
                    surface = _deepened(surface)
            except (cairo.Error, MemoryError, OSError):
                surface = None
        if len(_surfaces) > 256:
            _surfaces.clear()
        _surfaces[key] = surface
    return _surfaces[key]


def _vector_state(widget):
    """Close always draws its vector cross: dark at rest like the Shell's own windows, its
    red only in the hover glow (the pack's pink glass cross read as a red button at rest)."""
    parent = widget.get_parent()
    while parent is not None and not isinstance(parent, Gtk.Button):
        parent = parent.get_parent()
    return parent is not None and parent.get_style_context().has_class("ml-close")


def paint(widget, cr, name, size):
    """Paint NAME's glass at the exact device size; False leaves the vector to draw."""
    portal = name in ("browser", "compass", "gtk-compass")
    artwork = "browser" if portal else asset(name)
    if not artwork or _vector_state(widget):
        return False
    scale = widget.get_scale_factor()
    box = round(size * scale)
    # Compact glass on light themes and small glyphs; the clear glass only when the pack carries it.
    compact = LIGHT or size <= 24
    if portal:
        pixels = box
        surface = _portal_surface(pixels)
    else:
        pixels = fit(box, compact)
        if not pixels and not compact:
            compact, pixels = True, fit(box, True)
        surface = _surface(artwork, pixels, compact) if pixels else None
    if TRACE:
        with open(TRACE, "a") as trace:
            print(artwork, box, pixels, "compact" if compact else "clear", "miss" if surface is None else "hit", file=trace)
    if surface is None:
        return False
    width, height = widget.get_allocated_width(), widget.get_allocated_height()
    lift, press = getattr(widget, "lift", 0.0), getattr(widget, "press", 0.0)
    cr.save()
    if lift or press:
        # The dock's GlyphMotion eases the glyph up on hover and in on a press.
        zoom = 1 + .10 * lift - .07 * press
        cr.translate(width / 2, height / 2 - 2.0 * lift + .8 * press)
        cr.scale(zoom, zoom)
        cr.translate(-width / 2, -height / 2)
    # Whole device pixels keep the artwork sharp; a smaller shipped size is centred.
    cr.translate(round(((width - size) / 2 * scale) + (box - pixels) / 2) / scale,
                 round(((height - size) / 2 * scale) + (box - pixels) / 2) / scale)
    cr.scale(1 / scale, 1 / scale)
    cr.set_source_surface(surface, 0, 0)
    if not widget.is_sensitive():
        cr.paint_with_alpha(.5)
    else:
        cr.paint()
    cr.restore()
    return True


def attach(drawing, name, size):
    """Let a vector icon's DrawingArea show the glass artwork when the pack has it."""
    if name in ("browser", "compass", "gtk-compass") or asset(name):
        drawing.connect("draw", lambda widget, cr: paint(widget, cr, name, size))
    return drawing


def _portal_surface(pixels):
    if not cairo or not BUNDLED_ROOT or pixels <= 0:
        return None
    key = ("browser-portal", pixels)
    if key not in _surfaces:
        path = BUNDLED_ROOT / "icons/scalable/svg/browser.svg"
        try:
            image = GdkPixbuf.Pixbuf.new_from_file_at_scale(str(path), pixels, pixels, True)
        except GLib.Error:
            return None
        surface = cairo.ImageSurface(cairo.FORMAT_ARGB32, pixels, pixels)
        context = cairo.Context(surface)
        Gdk.cairo_set_source_pixbuf(context, image, 0, 0)
        context.paint()
        if len(_surfaces) > 256:
            _surfaces.clear()
        _surfaces[key] = surface
    return _surfaces[key]


class MaterialIcon(Gtk.DrawingArea):
    """A theme icon drawn from the pack; set_pixel_size works as on a Gtk.Image."""

    def __init__(self, size):
        super().__init__()
        self.pixel_size = size
        self.set_size_request(size, size)

    def set_pixel_size(self, size):
        if size != self.pixel_size:
            self.pixel_size = size
            self.set_size_request(size, size)
            self.queue_draw()


def themed_icon(name, size, mark=None):
    """A DrawingArea for a GTK theme icon name the pack draws, else None."""
    if not asset(name):
        return None
    drawing = MaterialIcon(size)
    context = drawing.get_style_context()
    for style_class in ("ml-vector-icon", "ml-material-icon"):
        context.add_class(style_class)

    def draw(widget, cr):
        size = widget.pixel_size
        if paint(widget, cr, name, size):
            return True
        # No artwork of this device size: the theme's own icon, at that size.
        scale = widget.get_scale_factor()
        theme = Gtk.IconTheme.get_default()
        info = theme.lookup_icon_for_scale(name, size, scale, Gtk.IconLookupFlags.FORCE_SIZE)
        if info is None:
            return False
        color = widget.get_style_context().get_color(widget.get_state_flags())
        pixbuf, _symbolic = info.load_symbolic(color, None, None, None)
        width, height = widget.get_allocated_width(), widget.get_allocated_height()
        cr.save()
        cr.translate((width - size) / 2, (height - size) / 2)
        cr.scale(1 / scale, 1 / scale)
        from gi.repository import Gdk
        Gdk.cairo_set_source_pixbuf(cr, pixbuf, 0, 0)
        cr.paint()
        cr.restore()
        return True

    drawing.connect("draw", draw)
    return drawing
