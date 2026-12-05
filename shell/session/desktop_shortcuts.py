#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The Keyboard shortcuts panel's model: a profile's rows, readable chords and named profiles.

A profile is the text the importers already read (``bindsym [flags] KEY COMMAND`` lines, mode
blocks). The panel shows its top-level ``bindsym`` lines as rows of Shortcut -> Action and edits
them in place, line for line, so everything else in the text (modes, bindcode, comments) is kept.
Named profiles are drafts kept beside the applied one; only Apply makes a profile the session's.
"""

from dataclasses import dataclass
import json
import re

from desktop_bindings import WORD, atomic_text, profile_path

MAX_PROFILES = 32
MAX_PROFILE_TEXT = 1024 * 1024
HEADER = "# Mainline Shell keyboard shortcuts"

# (key, English, Ukrainian, native command, Sway command). A Sway session reaches the chrome through ticks.
_TICK = "exec swaymsg -q -t send_tick mainline-desktop-"
ACTIONS = (
    ("launcher", "Search applications", "Пошук програм", "mainline launcher", _TICK + "launcher"),
    ("terminal", "Terminal", "Термінал", "mainline terminal", _TICK + "terminal"),
    ("overview", "Windows", "Вікна", "mainline overview", _TICK + "overview"),
    ("close", "Close window", "Закрити вікно", "kill", "kill"),
    ("dock", "Dock", "Док", "mainline dock", _TICK + "dock"),
    ("quick", "Quick settings", "Швидкі налаштування", "mainline quick", _TICK + "quick"),
    ("settings", "Configure panel", "Налаштувати панель", "mainline settings", _TICK + "settings"),
    ("bindings", "Keyboard shortcuts", "Клавіатурні скорочення", "mainline bindings", _TICK + "bindings"),
    ("window-menu", "Window menu", "Меню вікна", "mainline window-menu", None),
    ("snap-left", "Snap window left", "Вікно ліворуч", "mainline snap left", None),
    ("snap-right", "Snap window right", "Вікно праворуч", "mainline snap right", None),
    ("snap-restore", "Restore window", "Відновити вікно", "mainline snap restore", None),
    ("fullscreen", "Full screen", "На весь екран", "fullscreen toggle", "fullscreen toggle"),
    ("center", "Center window", "Вікно по центру", "move position center", "move position center"),
    ("focus-next", "Next window", "Наступне вікно", "focus next", "focus next"),
    *((f"workspace-{n}", f"Workspace {n}", f"Робочий стіл {n}", f"workspace {n}", f"workspace number {n}")
      for n in range(1, 5)),
)
# The session's own shortcuts before any profile (compositor/mainline.c handle_keybinding, desktop-sway.conf).
DEFAULTS = (("Super+space", "launcher"), ("Super+Return", "terminal"), ("Super+Tab", "overview"),
            ("Super+Shift+q", "close"), ("Super+d", "dock"), ("Super+p", "quick"), ("Super+comma", "settings"))
SNAP_DEFAULTS = (("Super+Left", "snap-left"), ("Super+Right", "snap-right"), ("Super+Down", "snap-restore"))

MODIFIER_NAMES = {"mod4": "Super", "super": "Super", "logo": "Super", "mod1": "Alt", "alt": "Alt",
                  "ctrl": "Ctrl", "control": "Ctrl", "shift": "Shift"}
KEY_NAMES = {"space": "Space", "return": "Enter", "comma": ",", "period": ".", "minus": "-", "equal": "=",
             "slash": "/", "backslash": "\\", "semicolon": ";", "apostrophe": "'", "grave": "`",
             "bracketleft": "[", "bracketright": "]", "escape": "Esc", "backspace": "Backspace",
             "delete": "Delete", "print": "Print", "tab": "Tab"}
TYPED_KEYS = {"space": "space", "enter": "Return", "return": "Return", ",": "comma", ".": "period", "-": "minus",
              "=": "equal", "/": "slash", "\\": "backslash", ";": "semicolon", "'": "apostrophe", "`": "grave",
              "[": "bracketleft", "]": "bracketright", "esc": "Escape", "escape": "Escape", "tab": "Tab",
              "←": "Left", "→": "Right", "↑": "Up", "↓": "Down", "left": "Left", "right": "Right", "up": "Up",
              "down": "Down", "print": "Print", "delete": "Delete", "backspace": "BackSpace", "home": "Home",
              "end": "End"}
TYPED_MODIFIERS = {"super": "Super", "win": "Super", "logo": "Super", "mod4": "Super", "alt": "Alt", "mod1": "Alt",
                   "ctrl": "Ctrl", "control": "Ctrl", "shift": "Shift"}
SAFE_KEY = re.compile(r"[A-Za-z0-9_]+\Z")


def catalog(direct, snap=True):
    """The actions this session can bind: (key, English, Ukrainian, command)."""
    found = []
    for key, english, ukrainian, native, sway in ACTIONS:
        command = native if direct else sway
        if command and (snap or not key.startswith("snap-")):
            found.append((key, english, ukrainian, command))
    return found


def default_text(direct, snap=True):
    commands = {key: command for key, _, _, command in catalog(direct, snap)}
    chords = DEFAULTS + (SNAP_DEFAULTS if direct and snap else ())
    lines = [HEADER]
    for chord, action in chords:
        if action in commands:
            lines.append(f"bindsym {chord if direct else chord.replace('Super+', 'Mod4+')} {commands[action]}")
    return "\n".join(lines) + "\n"


def display_chord(key):
    """Mod4+space -> Super+Space, as the renders and the dock's tooltips write chords."""
    *modifiers, trigger = key.split("+") if key else ("",)
    names = [MODIFIER_NAMES.get(part.casefold(), part) for part in modifiers]
    lowered = trigger.casefold()
    if lowered in KEY_NAMES:
        trigger = KEY_NAMES[lowered]
    elif len(trigger) == 1:
        trigger = trigger.upper()
    elif trigger:
        trigger = trigger[0].upper() + trigger[1:]
    return "+".join((*names, trigger))


def parse_chord(text):
    """A typed chord in the profile's spelling, or None: Super+Space -> Super+space, Super+, -> Super+comma."""
    text = text.strip().replace(" ", "")
    if not text:
        return None
    if text.endswith("++"):  # Ctrl++ binds the plus key
        parts = text[:-2].split("+") + ["plus"]
    else:
        parts = text.split("+")
    *modifiers, trigger = parts
    names = []
    for modifier in modifiers:
        name = TYPED_MODIFIERS.get(modifier.casefold())
        if not name or name in names:
            return None
        names.append(name)
    lowered = trigger.casefold()
    if lowered in TYPED_KEYS:
        trigger = TYPED_KEYS[lowered]
    elif len(trigger) == 1 and trigger.isalnum():
        trigger = trigger.lower()
    elif re.fullmatch(r"f([1-9]|1[0-9]|2[0-4])", lowered):
        trigger = "F" + lowered[1:]
    if not SAFE_KEY.fullmatch(trigger):
        return None
    return "+".join((*names, trigger))


@dataclass
class Row:
    line: int          # the physical line of the profile text
    flags: tuple
    key: str
    command: str

    def render(self, key=None, command=None):
        return " ".join(("bindsym", *self.flags, key or self.key, command if command is not None else self.command))


def rows(text):
    """The profile's top-level bindsym lines. Mode blocks, bindcode, variables and continued lines stay text."""
    found = []
    depth = 0
    physical = text.split("\n")
    for number, raw in enumerate(physical):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if line.endswith("\\"):
            return [row for row in found if row.line < number]  # a continued line: the rest stays text
        if line == "}":
            depth = max(0, depth - 1)
            continue
        if line.endswith("{"):
            depth += 1
            continue
        if depth or not line.startswith("bindsym ") or "$" in line:
            continue
        rest = line[len("bindsym"):].lstrip()
        flags = []
        key = None
        while (match := WORD.match(rest)):
            token = match[1]
            rest = rest[match.end():].lstrip()
            if token.startswith("--"):
                flags.append(token)
                continue
            key = token
            break
        if key and rest and not key.startswith(("'", '"')):
            found.append(Row(number, tuple(flags), key, rest))
    return found


def replace_line(text, number, line):
    physical = text.split("\n")
    if 0 <= number < len(physical):
        physical[number] = line
    return "\n".join(physical)


def append_line(text, line):
    return (text if not text or text.endswith("\n") else text + "\n") + line + "\n"


def action_of(command, actions):
    """The catalog key a row's command runs, or None for a command of its own."""
    spoken = " ".join(command.split())
    return next((key for key, _, _, known in actions if known == spoken), None)


def store_path():
    return profile_path().with_name("desktop-key-profiles.json")


def load_profiles(path=None):
    """(active, {name: text}) of the named drafts; empty when there are none yet."""
    try:
        document = json.loads((path or store_path()).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None, {}
    profiles = document.get("profiles") if isinstance(document, dict) else None
    if not isinstance(profiles, dict):
        return None, {}
    kept = {}
    for name, text in list(profiles.items())[:MAX_PROFILES]:
        if (isinstance(name, str) and isinstance(text, str) and 0 < len(name) <= 64 and
                not any(ord(char) < 32 for char in name) and len(text.encode("utf-8")) <= MAX_PROFILE_TEXT):
            kept[name] = text
    active = document.get("active")
    return (active if active in kept else None), kept


def save_profiles(active, profiles, path=None):
    if len(profiles) > MAX_PROFILES:
        raise ValueError(f"at most {MAX_PROFILES} keyboard profiles")
    atomic_text(path or store_path(), json.dumps({"schema": 1, "active": active, "profiles": profiles},
                                                 ensure_ascii=False, indent=1) + "\n")


def new_name(profiles, stem):
    number = 2
    while f"{stem} {number}" in profiles:
        number += 1
    return f"{stem} {number}"


def copy_name(profiles, name, suffix):
    number = 1
    while True:
        ending = f" ({suffix})" if number == 1 else f" ({suffix} {number})"
        candidate = name[:64 - len(ending)] + ending
        if candidate not in profiles:
            return candidate
        number += 1
