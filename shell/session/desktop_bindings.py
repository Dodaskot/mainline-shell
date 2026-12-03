#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compile selected i3/Sway keybindings into a separate Mainline profile."""

import argparse
from dataclasses import dataclass
import fcntl
import glob
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile


SET_NAME = re.compile(r"\$[A-Za-z_][A-Za-z_0-9-]*\Z")
VARIABLE = re.compile(r"(?<![\\$])\$[A-Za-z_][A-Za-z_0-9-]*")
WORD = re.compile(r"""\s*((?:[^\s'"\\]+|\\.|"(?:[^"\\]|\\.)*"|'[^']*')+)""")
SAFE_KEY = re.compile(r"[A-Za-z0-9_.:+-]+\Z")
STATIC_PATH = re.compile(r"""[^\0\n\r`$;|&<>]+\Z""")
KEYWORDS = {"focus", "move", "workspace", "layout", "floating", "fullscreen", "resize",
            "kill", "mode", "split", "sticky", "scratchpad", "reload", "nop", "exec",
            "border", "focus_follows_mouse", "mark", "unmark", "swap", "focus_wrapping"}
X11_PROGRAMS = {"xrandr", "xset", "xinput", "xdotool", "xprop", "i3-msg", "i3-nagbar", "i3lock", "xautolock", "arandr"}
FLAGS = {"--release", "--locked", "--inhibited", "--no-repeat", "--no-warn", "--to-code"}
MODIFIERS = {"shift": "Shift", "lock": "Lock", "control": "Ctrl", "ctrl": "Ctrl",
             "alt": "Mod1", "mod1": "Mod1", "mod2": "Mod2", "mod3": "Mod3",
             "mod4": "Mod4", "super": "Mod4", "logo": "Mod4", "mod5": "Mod5"}


def words(text, pattern=WORD):
    while text.strip():
        match = pattern.match(text)
        if not match:
            raise ValueError("unclosed quote or invalid token")
        token = match[1]
        yield shlex.split(token)[0], token
        text = text[match.end():]


def logical_lines(stream):
    pending = ""
    for number, line in enumerate(stream, 1):
        if not pending:
            start = number
        line = line.rstrip("\r\n")
        if (len(line) - len(line.rstrip("\\"))) % 2:
            pending += line[:-1]
            continue
        yield start, pending + line
        pending = ""
    if pending:
        yield start, pending


def scan(text, *, comments=False):
    """Split Sway command chains at separators outside quotes and criteria."""
    start = brackets = 0
    quote = None
    escaped = False
    for i, char in enumerate(text):
        if escaped:
            escaped = False
        elif char == "\\" and quote != "'":
            escaped = True
        elif quote:
            if char == quote:
                quote = None
        elif char in "'\"":
            quote = char
        elif char == "[":
            brackets += 1
        elif char == "]":
            brackets -= 1
            if brackets < 0:
                raise ValueError("unbalanced criteria")
        elif comments and char == "#" and not brackets and (i == 0 or text[i - 1].isspace()):
            text = text[:i]
            break
        elif not comments and not brackets and char in ",;":
            yield text[start:i].strip()
            start = i + 1
    if quote or escaped or brackets:
        raise ValueError("unclosed quote, escape or criteria")
    yield text[start:].strip()


def static_expand(text, variables):
    for _ in range(24):
        expanded = VARIABLE.sub(lambda found: variables.get(found[0], found[0]), text)
        if expanded == text:
            return expanded
        text = expanded
    raise ValueError("cyclic variable definitions")


def config_quote(value):
    if any(ord(char) < 32 for char in value):
        raise ValueError("control characters are not permitted in config values")
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'


def validate_actions(chain, dialect):
    notes = []
    for command in scan(chain):
        if not command:
            continue
        command = re.sub(r'^\[(?:[^]"]|"(?:[^"\\]|\\.)*")*\]\s*', "", command)
        tokens = words(command)
        action = next(tokens, ("", ""))[0]
        if action not in KEYWORDS:
            raise ValueError(f"{action or 'empty'} is outside the Sway binding command set")
        if action == "exec":
            program = next(tokens, ("", ""))[0]
            if program == "--no-startup-id":
                program = next(tokens, ("", ""))[0]
            if dialect == "i3" and Path(program).name in X11_PROGRAMS:
                raise ValueError("uses an X11-only command")
            if not program:
                raise ValueError("exec has no command")
            notes.append("exec_on_activation")
    return list(dict.fromkeys(notes))


@dataclass(frozen=True)
class Diagnostic:
    path: Path
    line: int
    code: str
    detail: str = ""

    def display(self):
        return f"{self.path}:{self.line}"


@dataclass(frozen=True)
class Binding:
    path: Path
    line: int
    mode: str
    kind: str
    flags: tuple
    key: str
    command: str

    def identity(self):
        symbols = self.key.rsplit("+", 1)
        if len(symbols) == 1:
            modifiers, key = (), symbols[0]
        else:
            modifiers, key = symbols
            modifiers = tuple(sorted(MODIFIERS.get(part.casefold(), part) for part in modifiers.split("+")))
        release = "--release" in self.flags
        device = next((flag for flag in self.flags if flag.startswith("--input-device=")), "")
        return self.mode, self.kind, modifiers, key, release, device, "--to-code" in self.flags

    def render(self):
        flags = tuple(config_quote(flag) if any(char.isspace() for char in flag) else flag for flag in self.flags)
        return " ".join((self.kind, *flags, self.key, self.command))


class Importer:
    def __init__(self):
        self.final = {}
        self.diagnostics = []
        self.visited = set()

    def diagnostic(self, path, line, code, detail=""):
        self.diagnostics.append(Diagnostic(path, line, code, detail))

    def import_files(self, sources):
        for dialect, path in sources:
            self.visited.clear()
            self.read(Path(path), dialect, {})
        return self

    def read(self, path, dialect, variables, mode="default"):
        path = path.resolve()
        if path in self.visited:
            return
        if len(self.visited) >= 128:
            raise ValueError("include limit reached")
        self.visited.add(path)
        try:
            if not path.is_file() or path.stat().st_size > 4 * 1024 * 1024:
                raise OSError("the configuration is not a supported regular file")
            with path.open(encoding="utf-8") as stream:
                self.parse(stream, path, dialect, variables, mode)
        except (OSError, UnicodeError) as error:
            self.diagnostic(path, 0, "source_unreadable", str(error))

    def parse(self, stream, path, dialect, variables, initial_mode="default"):
        mode = initial_mode
        ignored = 0
        for number, raw in logical_lines(stream):
            try:
                line = next(scan(raw.strip(), comments=True))
                if not line:
                    continue
                if ignored:
                    if line.endswith("{"):
                        ignored += 1
                    elif line == "}":
                        ignored -= 1
                    continue
                if line == "}":
                    mode = initial_mode
                    continue
                parts = line.split(maxsplit=1)
                if len(parts) != 2:
                    continue
                directive, rest = parts
                rest = rest.strip()
                if directive == "set":
                    self.set_variable(rest, variables)
                elif directive == "include":
                    self.include(rest, path, number, dialect, variables, mode)
                elif directive == "mode" and rest.endswith("{"):
                    mode_name, = shlex.split(static_expand(rest[:-1], variables))
                    if not mode_name or "$" in mode_name or mode != initial_mode:
                        raise ValueError("mode requires a static name at the top level")
                    mode = mode_name
                elif directive in ("bindsym", "bindcode"):
                    self.add_binding(path, number, mode, dialect, directive, rest, variables)
                elif directive in ("exec", "exec_always"):
                    self.diagnostic(path, number, "autostart_ignored")
                elif directive in ("output", "input", "bar", "bindgesture", "bindswitch", "for_window"):
                    self.diagnostic(path, number, "non_binding_ignored", directive)
                if directive != "mode" and rest.endswith("{"):
                    ignored = 1
            except (ValueError, IndexError) as error:
                self.diagnostic(path, number, "unsupported", str(error))
        if mode != initial_mode or ignored:
            self.diagnostic(path, number, "unsupported", "unclosed configuration block")

    def set_variable(self, text, variables):
        pieces = text.split(maxsplit=1)
        if len(pieces) != 2 or not SET_NAME.fullmatch(pieces[0]):
            raise ValueError("set requires a named variable and value")
        name, value = pieces
        variables[name] = next(scan(value, comments=True))

    def include(self, text, path, number, dialect, variables, mode):
        config = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")
        roots = {"$HOME": str(Path.home()), "$XDG_CONFIG_HOME": str(config)}
        expanded = static_expand(text, {**roots, **variables})
        if not STATIC_PATH.fullmatch(expanded):
            self.diagnostic(path, number, "dynamic_include")
            return
        for word, _ in words(expanded):
            if word.startswith("~") and not word.startswith("~/"):
                self.diagnostic(path, number, "dynamic_include")
                continue
            target = Path(word).expanduser()
            if not target.is_absolute():
                target = path.parent / target
            includes = sorted(glob.glob(str(target)))
            if not includes:
                self.diagnostic(path, number, "include_missing", word)
            for included in includes:
                self.read(Path(included), dialect, variables, mode)

    def check_binding(self, binding, dialect):
        return binding.identity(), validate_actions(binding.command, dialect)

    def prepare_binding(self, binding, dialect):
        return binding

    def add_binding(self, path, number, mode, dialect, kind, text, variables):
        text = static_expand(next(scan(text, comments=True)), variables)
        flags = []
        while (match := WORD.match(text)):
            token = shlex.split(match[1])[0]
            text = text[match.end():].lstrip()
            if not token.startswith("--"):
                key, chain = token, text
                break
            if token == "--whole-window" or token == "--border":
                raise ValueError("mouse bindings are outside this profile")
            if token not in FLAGS and not token.startswith("--input-device="):
                raise ValueError(f"unsupported binding option {token}")
            flags.append(token)
        else:
            raise ValueError("missing shortcut or command")
        if not SAFE_KEY.fullmatch(key) or not chain or "\x00" in chain:
            raise ValueError("invalid shortcut or empty command")
        binding = self.prepare_binding(Binding(path, number, mode, kind, tuple(flags), key, chain), dialect)
        identity, notes = self.check_binding(binding, dialect)
        for note in notes:
            self.diagnostic(path, number, note)
        if old := self.final.pop(identity, None):
            self.diagnostic(path, number, "conflict", f"{old.path}:{old.line}")
        self.final[identity] = binding

    def render(self):
        groups = {}
        for binding in self.final.values():
            groups.setdefault(binding.mode, []).append(binding.render())
        lines = ["# Generated by Mainline Shell. Import reads the source files as data."]
        lines.extend(groups.pop("default", ()))
        for mode, keys in groups.items():
            lines.append(f"mode {config_quote(mode)} {{")
            lines.extend("    " + item for item in keys)
            lines.append("}")
        return "\n".join(lines) + "\n"


def atomic_text(path, text):
    path.parent.mkdir(parents=True, mode=0o700, exist_ok=True)
    file_descriptor, temporary = tempfile.mkstemp(prefix=".binding-", dir=path.parent)
    try:
        with os.fdopen(file_descriptor, "w", encoding="utf-8") as stream:
            stream.write(text)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    finally:
        Path(temporary).unlink(missing_ok=True)


def include_line(path):
    if not STATIC_PATH.fullmatch(str(path)):
        raise ValueError("This path cannot be included safely by Sway")
    return f"include {config_quote(str(path))}\n"


def profile_path():
    root = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")
    return root / "mainline-shell" / "desktop-keys.conf"


def effective_config(base, profile):
    result = include_line(base)
    if profile.is_file():
        result += include_line(profile)
    return result


def launch_config(base, runtime):
    directory = Path(tempfile.mkdtemp(prefix="ml-profile.", dir=runtime))
    destination = directory / "desktop.conf"
    active = directory / "keys.conf"
    profile = profile_path()
    # Treat a hand-edited profile the same way as an imported config: only
    # binding lines can enter the effective session config.
    if profile.is_file():
        compiled = Importer().import_files((("sway", profile),)).render()
    else:
        compiled = ""
    atomic_text(active, compiled)
    atomic_text(destination, effective_config(base, active))
    return destination


def apply_config(sway, base, runtime, content):
    path = profile_path()
    path.parent.mkdir(parents=True, mode=0o700, exist_ok=True)
    active = runtime / "keys.conf"
    env = dict(os.environ, WLR_BACKENDS="headless", WLR_RENDERER="pixman", WLR_LIBINPUT_NO_DEVICES="1")
    backend = env.get("MAINLINE_SHELL_COMPOSITOR", "sway")
    with (path.parent / "desktop-keys.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        with tempfile.TemporaryDirectory(prefix="ml-bind-check.", dir=runtime) as work:
            pending = Path(work) / "keybindings.conf"
            test_config = Path(work) / "config"
            atomic_text(pending, content)
            atomic_text(test_config, effective_config(base, pending))
            checked = subprocess.run([backend, "--validate", "--config", str(test_config)], env=env,
                                     capture_output=True, text=True, timeout=8)
            if checked.returncode:
                raise ValueError(checked.stderr.strip() or "Invalid bindings for this Sway backend")
        before = active.read_text(encoding="utf-8")
        atomic_text(active, content)
        try:
            sway.command("reload")
            atomic_text(path, content)
        except (OSError, ValueError):
            atomic_text(active, before)
            sway.command("reload")
            raise


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--launch-config", type=Path)
    parser.add_argument("--runtime", type=Path)
    parser.add_argument("--i3", type=Path)
    parser.add_argument("--sway", type=Path)
    args = parser.parse_args()
    if args.launch_config:
        print(launch_config(args.launch_config, args.runtime))
    else:
        imported = Importer().import_files((key, value) for key, value in (("i3", args.i3), ("sway", args.sway)) if value)
        print(imported.render(), end="")
        for item in imported.diagnostics:
            print(item.display(), item.code, item.detail, file=sys.stderr)
