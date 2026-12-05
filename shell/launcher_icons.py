# SPDX-License-Identifier: MIT
"""Find desktop-entry icons in the user's icon theme without GTK.

The Icon Theme Specification (freedesktop.org, 0.13) in plain Python: index.theme, Inherits, hicolor, Fixed /
Scalable / Threshold directories, sizes and scales, then /usr/share/pixmaps. Only files are read; nothing is run.
The renderer rasters the file at the device's own pixels (ui/icon_raster.h); ui/icon_theme.h is the same lookup
in C, and shell/tests/test_icon_pipeline.py checks both against one fixture theme.
"""
import configparser
import os
from pathlib import Path

SIZE = 96  # device pixels the renderer draws at most; the closest file wins, a scalable one covers every size
EXTENSIONS = ("png", "svg", "xpm")
MAX_BYTES = 8 * 1024 * 1024


def base_dirs():
    """$HOME/.icons, $XDG_DATA_HOME/icons and each $XDG_DATA_DIRS/icons, in the spec's order."""
    home = Path.home()
    data_home = Path(os.environ.get("XDG_DATA_HOME") or home / ".local/share")
    data_dirs = [Path(item) for item in (os.environ.get("XDG_DATA_DIRS") or "/usr/local/share:/usr/share").split(":") if item]
    return [home / ".icons", data_home / "icons", *(item / "icons" for item in data_dirs)], data_dirs


_LISTINGS = {}


def listing(directory):
    """The file names of DIRECTORY (a string), read once: a theme has hundreds of directories."""
    names = _LISTINGS.get(directory)
    if names is None:
        try:
            names = frozenset(os.listdir(directory))
        except OSError:
            names = frozenset()
        _LISTINGS[directory] = names
    return names


def candidate(directory, name, extension):
    file = f"{name}.{extension}"
    if file not in listing(str(directory)):
        return None
    path = directory / file
    return path if usable(path) else None


def usable(path):
    try:
        info = path.stat()
    except OSError:
        return False
    return path.is_file() and 0 < info.st_size <= MAX_BYTES


class Theme:
    """One theme's index.theme: its directories with their sizes and its parents."""

    def __init__(self, name, dirs, parents):
        self.name, self.dirs, self.parents = name, dirs, parents


def load_theme(name, bases, cache):
    if not name or "/" in name:
        return None
    if name in cache:
        return cache[name]
    cache[name] = None
    for base in bases:
        index = base / name / "index.theme"
        parser = configparser.ConfigParser(interpolation=None, strict=False)
        parser.optionxform = str
        try:
            if not parser.read(index, encoding="utf-8"):
                continue
        except (configparser.Error, UnicodeDecodeError, OSError):
            continue
        if not parser.has_section("Icon Theme"):
            continue
        head = parser["Icon Theme"]
        parents = [item.strip() for item in head.get("Inherits", "").split(",") if item.strip()]
        dirs, seen = [], set()
        for key in ("Directories", "ScaledDirectories"):
            for group in (item.strip() for item in head.get(key, "").split(",")):
                if not group or group in seen or not parser.has_section(group):
                    continue
                section = parser[group]
                try:
                    size = int(section.get("Size", "0"))
                except ValueError:
                    continue
                if size <= 0:
                    continue
                seen.add(group)

                def number(field, default):
                    try:
                        return int(section.get(field, default))
                    except ValueError:
                        return default
                kind = section.get("Type", "Threshold").strip()
                dirs.append({"path": group, "size": size, "scale": max(1, number("Scale", 1)),
                             "min": number("MinSize", size), "max": number("MaxSize", size),
                             "threshold": number("Threshold", 2),
                             "type": kind if kind in ("Fixed", "Scalable") else "Threshold"})
        cache[name] = Theme(name, dirs, parents)
        return cache[name]
    return None


def matches(entry, size, scale):
    if entry["scale"] != scale:
        return False
    if entry["type"] == "Fixed":
        return entry["size"] == size
    if entry["type"] == "Scalable":
        return entry["min"] <= size <= entry["max"]
    return entry["size"] - entry["threshold"] <= size <= entry["size"] + entry["threshold"]


def distance(entry, size, scale):
    want = size * scale
    if entry["type"] == "Fixed":
        return abs(entry["size"] * entry["scale"] - want)
    if entry["type"] == "Scalable":
        low, high = entry["min"] * entry["scale"], entry["max"] * entry["scale"]
    else:
        if want < (entry["size"] - entry["threshold"]) * entry["scale"]:
            return entry["min"] * entry["scale"] - want
        if want > (entry["size"] + entry["threshold"]) * entry["scale"]:
            return want - entry["max"] * entry["scale"]
        return 0
    if want < low:
        return low - want
    if want > high:
        return want - high
    return 0


def theme_index(theme, bases):
    """Every icon file of THEME by name, in the spec's order (directory, base directory, extension): built once from
    the directory listings, as GTK's icon-theme.cache would give it."""
    index = getattr(theme, "index", None)
    if index is not None:
        return index
    index = {}
    for number, entry in enumerate(theme.dirs):
        for base in bases:
            location = os.path.join(base, theme.name, entry["path"])
            found = {}
            for file in listing(location):
                stem, dot, extension = file.rpartition(".")
                if dot and extension in EXTENSIONS:
                    found.setdefault(stem, []).append(extension)
            for stem, extensions in found.items():
                for extension in sorted(extensions, key=EXTENSIONS.index):
                    index.setdefault(stem, []).append((number, os.path.join(location, f"{stem}.{extension}")))
    theme.index = index
    return index


def lookup_in(theme, name, size, scale, bases):
    candidates = theme_index(theme, bases).get(name, ())
    for number, path in candidates:
        if matches(theme.dirs[number], size, scale) and usable(Path(path)):
            return Path(path)
    best, closest = None, None
    for number, path in candidates:
        gap = distance(theme.dirs[number], size, scale)
        if (closest is None or gap < closest) and usable(Path(path)):
            best, closest = Path(path), gap
    return best


def lookup_helper(theme_name, name, size, scale, bases, cache, depth=0):
    theme = load_theme(theme_name, bases, cache) if depth < 12 else None
    if theme is None:
        return None
    found = lookup_in(theme, name, size, scale, bases)
    if found:
        return found
    for parent in theme.parents:
        found = lookup_helper(parent, name, size, scale, bases, cache, depth + 1)
        if found:
            return found
    return None


def theme_name():
    """MAINLINE_ICON_THEME, GSettings' icon-theme (dconf, read by GIO), gtk-3.0/settings.ini, else hicolor."""
    forced = os.environ.get("MAINLINE_ICON_THEME", "")
    if forced and "/" not in forced:
        return forced
    try:
        import gi
        gi.require_version("Gio", "2.0")
        from gi.repository import Gio
        source = Gio.SettingsSchemaSource.get_default()
        schema = source.lookup("org.gnome.desktop.interface", True) if source else None
        if schema and schema.has_key("icon-theme"):
            value = Gio.Settings.new("org.gnome.desktop.interface").get_string("icon-theme")
            if value and "/" not in value:
                return value
    except (ImportError, ValueError):
        pass
    config = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config") / "gtk-3.0/settings.ini"
    parser = configparser.ConfigParser(interpolation=None, strict=False)
    try:
        parser.read(config, encoding="utf-8")
        value = parser.get("Settings", "gtk-icon-theme-name", fallback="").strip()
        if value and "/" not in value:
            return value
    except (configparser.Error, UnicodeDecodeError, OSError):
        pass
    return "hicolor"


class IconTheme:
    """The user's theme with its parents and hicolor, as one lookup."""

    def __init__(self, name=None):
        self.name = name or theme_name()
        self.bases, self.data_dirs = base_dirs()
        self.cache = {}

    def lookup(self, name, size=SIZE, scale=1):
        """The file of icon NAME (a theme name or an absolute path), or None."""
        if not name or size <= 0:
            return None
        if name.startswith("/"):
            path = Path(name)
            return path if usable(path) else None
        if "/" in name or len(name) > 200:
            return None
        scale = max(1, scale)
        for theme in (self.name, "hicolor"):
            found = lookup_helper(theme, name, size, scale, self.bases, self.cache)
            if found:
                return found
        for directory in self.data_dirs:
            for extension in EXTENSIONS:
                path = candidate(directory / "pixmaps", name, extension)
                if path:
                    return path
        return None


def icon_theme():
    return IconTheme()


def icon_file(theme, icon, size=SIZE):
    """A GIcon's file path as a string: a file icon's own, or the first of a themed icon's names the theme has."""
    names = []
    if hasattr(icon, "get_file"):
        path = icon.get_file().get_path()
        names = [path] if path else []
    elif hasattr(icon, "get_names"):
        names = list(icon.get_names())
    for name in names:
        found = theme.lookup(name, size)
        if found:
            return str(found)
    return None
