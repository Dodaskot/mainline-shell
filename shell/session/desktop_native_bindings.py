#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Translate imported shortcuts to typed Mainline compositor actions."""

import argparse
import ctypes
from dataclasses import replace
from functools import cache
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

from desktop_bindings import Importer, MODIFIERS, WORD, X11_PROGRAMS, profile_path, scan, words


MOD_BITS = {name: 1 << index for index, name in enumerate(
    ("Shift", "Lock", "Ctrl", "Mod1", "Mod2", "Mod3", "Mod4", "Mod5"))}
DIRECTIONS = {"left", "right", "up", "down"}
OUTPUT_NAME = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]*\Z")
DEVICE_ID = re.compile(r"[0-9]+:[0-9]+:[^\s\x00]+\Z")
QUOTED_COMMAND = re.compile(r"""(?:"(?:[^"\\]|\\.)*"|'[^']*')\Z""")
EXEC_WORD = re.compile(r"""\s*(&&|(?:[^\s'"\\&]+|\\.|"(?:[^"\\]|\\.)*"|'[^']*')+)""")
APP_ACTIONS = {"launcher", "dock", "overview", "quick", "settings", "terminal", "bindings", "window-menu"}
TILING_ACTIONS = {"layout", "split", "floating", "sticky", "scratchpad", "swap", "mark", "unmark",
                  "border", "focus_follows_mouse", "focus_wrapping"}
SKIPPED = {"exec_on_activation", "conflict"}
MAX_PROFILE_BYTES = 1024 * 1024
MAX_BINDINGS = 512
DEFAULT_CHORDS = {
    "launcher": ("space", 65), "dock": ("d", 40), "overview": ("tab", 23),
    "quick": ("p", 33), "settings": ("comma", 59), "terminal": ("return", 36),
}


def native_profile_path():
    existing = profile_path().with_name("desktop-native-keys.json")
    return existing if existing.is_absolute() else Path.home() / ".config" / "mainline-shell" / existing.name


def shortcut_labels(document):
    """Show session-wide shortcuts and hide default labels where a profile shadows them."""
    labels = {action: f"Super+{key.title()}" for action, (key, _) in DEFAULT_CHORDS.items()}
    labels.update(launcher="Super+Space", settings="Super+,", terminal="Super+Enter")
    entries = document.get("bindings", [])
    if not isinstance(entries, list):
        return labels
    configured = {}
    for entry in entries:
        if not isinstance(entry, dict) or entry.get("mode") != "default":
            continue
        key = entry.get("key")
        if entry.get("mods") == MOD_BITS["Mod4"]:
            for name, (symbol, code) in DEFAULT_CHORDS.items():
                if key == code or isinstance(key, str) and key.casefold() == symbol:
                    labels.pop(name, None)
        if entry.get("group") or entry.get("device") or entry.get("inhibited"):
            continue
        actions = entry.get("actions")
        label = entry.get("label")
        if isinstance(actions, list) and len(actions) == 1 and isinstance(actions[0], dict) and isinstance(label, str):
            command = actions[0]
            if command.get("op") == "shell" and isinstance(command.get("target"), str):
                configured[command["target"]] = label
    return {**labels, **configured}


def clean_text(value, limit):
    if not value or len(value.encode("utf-8")) >= limit or any(ord(char) < 32 for char in value):
        raise ValueError("a profile field is empty, too long or contains a control character")
    return value


@cache
def xkbcommon():
    library = ctypes.CDLL("libxkbcommon.so.0")
    library.xkb_keysym_from_name.argtypes = (ctypes.c_char_p, ctypes.c_int)
    library.xkb_keysym_from_name.restype = ctypes.c_uint32
    library.xkb_keysym_to_lower.argtypes = (ctypes.c_uint32,)
    library.xkb_keysym_to_lower.restype = ctypes.c_uint32
    return library


def keysym_identity(name):
    library = xkbcommon()
    symbol = library.xkb_keysym_from_name(name.encode("ascii"), 1)  # XKB_KEYSYM_CASE_INSENSITIVE
    return library.xkb_keysym_to_lower(symbol) if symbol else name.casefold()


def chord(binding):
    *prefix, trigger = binding.key.split("+")
    mods = group = 0
    for modifier in prefix:
        modifier = modifier.casefold()
        if re.fullmatch(r"group[1-4]", modifier) and not group:
            group = int(modifier[-1])
            continue
        bit = MOD_BITS.get(MODIFIERS.get(modifier, ""), 0)
        if not bit or mods & bit:
            raise ValueError(f"unknown or duplicate modifier {modifier}")
        mods |= bit

    flags = set(binding.flags)
    if "--locked" in flags:
        raise ValueError("--locked is unavailable while the native session locker owns input")
    devices = [flag.split("=", 1)[1] for flag in binding.flags if flag.startswith("--input-device=")]
    if len(devices) > 1:
        raise ValueError("one input device selector is permitted per binding")
    device = devices[0] if devices else "*"
    if device in ("*", "type:keyboard"):
        device = ""
    elif not DEVICE_ID.fullmatch(device):
        raise ValueError("expected a vendor:product:name input device selector")
    else:
        clean_text(device, 256)

    kind = "symbol"
    if binding.kind == "bindcode":
        if "--to-code" in flags or not trigger.isdecimal() or not 8 <= int(trigger) <= 775:
            raise ValueError("bindcode requires one XKB keycode in 8–775")
        kind, trigger = "code", int(trigger)
    elif "--to-code" in flags:
        kind = "physical-symbol"
    return dict(kind=kind, key=trigger, mods=mods, group=group, device=device,
                release="--release" in flags, repeat="--no-repeat" not in flags,
                inhibited="--inhibited" in flags)


def distance(parts, default=10):
    if not parts:
        return default
    # A floating window uses the pixel alternative of `N px or N ppt`.
    if len(parts) == 5 and parts[1:3] == ["px", "or"] and parts[3].isdecimal() and parts[4] == "ppt":
        parts = parts[:2]
    if len(parts) not in (1, 2) or (len(parts) == 2 and parts[1] != "px") or not parts[0].isdecimal():
        raise ValueError("expected a positive pixel distance")
    if not 1 <= int(parts[0]) <= 4096:
        raise ValueError("pixel distance must be in 1–4096")
    return int(parts[0])


def literal_exec_argv(tokens):
    if not tokens or not tokens[0][0] or len(tokens) > 32:
        raise ValueError("exec requires a program and at most 31 arguments")
    for _, token in tokens:
        quote = None
        escaped = False
        for char in token:
            if escaped:
                escaped = False
            elif char == "\\" and quote != "'":
                escaped = True
            elif char == quote:
                quote = None
            elif quote is None and char in "'\"":
                quote = char
            elif (quote is None and char in "~*?[]{}|&<>#()") or (quote != "'" and char in "$`"):
                raise ValueError("exec requires literal argv. Put shell syntax in an explicit shell command argument")
    argv = [value for value, _ in tokens]
    for arg in argv:
        if arg:
            clean_text(arg, 4096)
    if Path(argv[0]).name in X11_PROGRAMS | {"sway", "swaymsg", "i3"}:
        raise ValueError("exec requires an application usable in the native Wayland session")
    return argv


def exec_tokens(raw, *, pattern=WORD):
    tokens = list(words(raw, pattern))
    if tokens and tokens[0][0] == "--no-startup-id":
        tokens.pop(0)
    return tokens


def exec_action(raw):
    return {"op": "exec", "argv": literal_exec_argv(exec_tokens(raw))}


def quote_exec_arg(arg):
    # Also quote comma and semicolon, which delimit Mainline binding actions.
    return "'" + arg.replace("'", """'"'"'""") + "'"


def import_exec(raw):
    tokens = exec_tokens(raw, pattern=EXEC_WORD)
    if len(tokens) == 1 and QUOTED_COMMAND.fullmatch(tokens[0][1]):
        # i3 and Sway treat a sole quoted exec argument as command text.
        tokens = list(words(tokens[0][0], EXEC_WORD))
    commands = []
    current = []
    for token in tokens:
        if token[1] == "&&":
            commands.append(literal_exec_argv(current))
            current = []
        else:
            current.append(token)
    commands.append(literal_exec_argv(current))
    if len(commands) == 1:
        argv = commands[0]
    else:
        # Emit a shell expression built exclusively from validated literal
        # arguments. The shell is launched by the compositor on activation.
        chain = " && ".join(" ".join(map(quote_exec_arg, args)) for args in commands)
        argv = ["/bin/sh", "-c", chain]
    return "exec " + " ".join(map(quote_exec_arg, argv))


def workspace_number(args):
    # Sway's `number` selector accepts a numeric prefix on a workspace label.
    # The number is the identity even when the displayed name has a suffix.
    explicit = args[:1] == ["number"]
    if explicit:
        args = args[1:]
    pattern = r"([0-9]{1,2})(?::.*)?" if explicit else r"([0-9]{1,2})"
    match = re.fullmatch(pattern, args[0]) if len(args) == 1 else None
    if not match or not 1 <= int(match[1]) <= 10:
        raise ValueError("native workspaces use a number from 1 to 10 on the current display")
    return int(match[1])


def action(command):
    if command.startswith("["):
        raise ValueError("window criteria require a matching window-selection policy")
    parts = list(words(command))
    if not parts:
        raise ValueError("empty command in binding chain")
    op = parts[0][0]
    args = [value for value, _ in parts[1:]]
    if op in TILING_ACTIONS:
        raise ValueError(f"{op} requires the workspace or tiling policy")
    if op == "focus" and args and args[0] in {"parent", "child", "mode_toggle", "tiling", "floating"}:
        raise ValueError(f"focus {args[0]} requires the tiling policy")
    if op == "focus" and len(args) == 1 and args[0] in DIRECTIONS | {"next", "prev"}:
        return {"op": "focus", "target": args[0]}
    if op == "focus" and len(args) == 2 and args[0] == "output" and OUTPUT_NAME.fullmatch(args[1]):
        return {"op": "focus-output", "target": args[1]}
    if op == "workspace":
        return {"op": "workspace", "amount": workspace_number(args)}
    if op == "move" and args and args[0] in {"window", "container"}:
        args = args[1:]
    if op == "move" and args[:2] == ["to", "workspace"]:
        return {"op": "move-workspace", "amount": workspace_number(args[2:])}
    if op == "move" and len(args) == 3 and args[:2] == ["to", "output"] and OUTPUT_NAME.fullmatch(args[2]):
        return {"op": "move-output", "target": args[2]}
    if op == "move" and args and args[0] in DIRECTIONS:
        return {"op": "move", "target": args[0], "amount": distance(args[1:])}
    if op == "move" and args == ["position", "center"]:
        return {"op": "center"}
    if op == "resize" and len(args) >= 2 and args[0] in {"grow", "shrink"} and args[1] in {"width", "height"}:
        return {"op": "resize", "target": args[1], "amount": (1 if args[0] == "grow" else -1) * distance(args[2:])}
    if op == "fullscreen" and args in ([], ["toggle"], ["enable"], ["disable"]):
        return {"op": "fullscreen", "target": args[0] if args else "toggle"}
    if op == "mode" and len(args) == 1:
        return {"op": "mode", "target": clean_text(args[0], 128)}
    if op == "mainline" and len(args) == 1 and args[0] in APP_ACTIONS:
        return {"op": "shell", "target": args[0]}
    if op == "mainline" and len(args) == 2 and args[0] == "snap" and args[1] in {"left", "right", "restore"}:
        return {"op": "snap", "target": args[1]}
    if op == "exec":
        return exec_action(command.lstrip()[len(parts[0][1]):])
    if op == "nop" or (op in {"kill", "reload"} and not args):
        return {"op": op}
    raise ValueError(f"unsupported native {op} command or arguments")


class NativeImporter(Importer):
    def __init__(self):
        super().__init__()
        self.parsed = {}

    def prepare_binding(self, binding, dialect):
        if dialect == "mainline":
            return binding
        commands = []
        original = list(scan(binding.command))
        for command in original:
            parts = command.split(maxsplit=1)
            if parts and parts[0] == "exec":
                command = import_exec(parts[1] if len(parts) == 2 else "")
            commands.append(command)
        return replace(binding, command=", ".join(commands)) if commands != original else binding

    def check_binding(self, binding, dialect):
        entered = chord(binding)
        commands = [action(part) for part in scan(binding.command)]
        if len(commands) > 16:
            raise ValueError("at most 16 actions per binding")
        if any(command["op"] == "reload" for command in commands):
            raise ValueError("use Apply profile to reload native bindings")
        key = entered["key"] if entered["kind"] == "code" else keysym_identity(entered["key"])
        identity = (binding.mode, entered["kind"], key, entered["mods"],
                    entered["group"], entered["device"], entered["release"], entered["inhibited"])
        # An overwritten definition is no longer needed for publication.
        self.parsed.pop(self.final.get(identity), None)
        self.parsed[binding] = dict(entered, mode=clean_text(binding.mode, 128),
                                    label=binding.key, source=f"{binding.path}:{binding.line}", actions=commands)
        notes = ["exec_on_activation"] if any(item["op"] == "exec" for item in commands) else []
        return identity, notes

    def from_text(self, text):
        if len(text.encode("utf-8")) > MAX_PROFILE_BYTES:
            raise ValueError("profile exceeds the size limit")
        self.parse(text.splitlines(), native_profile_path().with_suffix(".conf"), "mainline", {})
        return self

    def document(self):
        entries = [self.parsed[binding] for binding in self.final.values()]
        if len(entries) > MAX_BINDINGS:
            raise ValueError("profile exceeds 512 bindings")
        return {"schema": 1, "text": self.render(), "bindings": entries}


def apply_native(control, imported, *, apply=True):
    data = json.dumps(imported.document(), ensure_ascii=False).encode("utf-8")
    if len(data) > MAX_PROFILE_BYTES:
        raise ValueError("compiled profile exceeds the size limit")
    # The helper passes an already open file descriptor to this Wayland display.
    with tempfile.NamedTemporaryFile(dir=os.environ.get("XDG_RUNTIME_DIR")) as candidate:
        candidate.write(data)
        candidate.flush()
        command = "apply-bindings" if apply else "check-bindings"
        result = subprocess.run([control, command, candidate.name], capture_output=True, text=True, timeout=5)
    if result.returncode:
        raise ValueError(result.stderr.strip() or "The Mainline compositor declined the key profile")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", type=Path)
    parser.add_argument("--control", type=Path, required=True)
    parser.add_argument("--apply", action="store_true", help="apply instead of only validating the profile")
    options = parser.parse_args()
    imported = NativeImporter().import_files((("sway", options.profile),))
    for item in imported.diagnostics:
        if item.code not in SKIPPED:
            parser.error(f"{item.display()} {item.code} {item.detail}")
    try:
        apply_native(options.control, imported, apply=options.apply)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.error(str(error))
