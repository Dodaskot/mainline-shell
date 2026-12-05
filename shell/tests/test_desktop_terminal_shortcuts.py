#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify the renderer Terminal's clipboard shortcuts and menu in both native keyboard groups."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import time

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import wait_for


TERMINAL_MARKER = "PTY-GROUP • Ґанок"
CLIPBOARD_MARKER = "External Unicode • Єнот 42"
FOREGROUND_FIXTURE = """
from pathlib import Path
import signal
import sys

directory = Path(sys.argv[1])

def interrupt(*_):
    (directory / "interrupted").touch()
    sys.exit(0)

signal.signal(signal.SIGINT, interrupt)
(directory / "foreground-ready").touch()
signal.pause()
"""


def exercise(lib, artifacts, group, expected_letter):
    artifacts.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="term-group-", dir=os.environ["XDG_RUNTIME_DIR"]) as private, ExitStack() as stack:
        runtime = Path(private)
        home = runtime / "home"
        home.mkdir()
        (runtime / "foreground.py").write_text(FOREGROUND_FIXTURE)
        (home / ".bashrc").write_text(f"""
PS1='term $ '
printf '%s\n' '{TERMINAL_MARKER}'
test -t 0 && test -t 1 && tty > "$ML_PROBE/tty"
IFS= read -r layout
printf '%s' "$layout" > "$ML_PROBE/layout"
printf '\n%s\n' 'CLIPBOARD INPUT'
IFS= read -r text
printf '%s' "$text" > "$ML_PROBE/paste"
printf 'RECEIVED: %s\n' "$text"
python3 "$ML_PROBE/foreground.py" "$ML_PROBE"
""")
        env = dict(os.environ, XDG_RUNTIME_DIR=private, HOME=str(home), XDG_CONFIG_HOME=str(runtime / "config"),
                   ML_PROBE=private, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
                   WLR_HEADLESS_OUTPUTS="1", LC_ALL="C.UTF-8", LANGUAGE="en", GDK_BACKEND="wayland",
                   GTK_USE_PORTAL="0", DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"], env,
                                                 artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((s.name for s in runtime.glob("wayland-*") if s.is_socket()), None),
                                          "private direct Wayland output", compositor)
        terminal = stack.enter_context(process([lib.parent.parent / "bin/mainline-shell", "--desktop-page", "terminal",
                                                "--directory", home], dict(env, SHELL="/bin/bash"),
                                               artifacts / "terminal.log"))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"

        def contents(name):
            path = runtime / name
            return path.read_text() if path.exists() else None

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=5)

        def clipboard(*options):
            return subprocess.run(["wl-paste", "--no-newline", *options], env=env, capture_output=True,
                                  text=True, timeout=5).stdout

        def key(code, mods=0):
            for step in (f"m {mods} {group}", f"k {code} 1", f"k {code} 0", f"m 0 {group}"):
                keyboard.stdin.write(step + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"

        def snap(name):
            run("grim", artifacts / f"{name}.png")

        control = lib / "mainline-desktop-control"

        def window():
            return next((w for w in json.loads(run(control, "state"))["windows"]
                         if w["pid"] == terminal.pid and w["rect"]["width"] > 0), None)

        tty = wait_for(lambda: contents("tty"), "real PTY", terminal).strip()
        assert tty.startswith("/dev/pts/"), tty
        mapped = wait_for(window, "mapped terminal window", terminal)
        run(control, "window", str(mapped["id"]), "focus")
        wait_for(lambda: window()["focused"], "terminal focus", terminal)
        snap("01-focus")
        key(30)
        key(28)
        assert wait_for(lambda: contents("layout"), "physical A in active group", terminal) == expected_letter

        owner = stack.enter_context(subprocess.Popen(["wl-copy", "--foreground", "--type", "text/plain;charset=utf-8"],
                                                     env=env, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                                                     stderr=subprocess.DEVNULL))
        stack.callback(owner.terminate)
        owner.stdin.write(CLIPBOARD_MARKER.encode())
        owner.stdin.close()
        wait_for(lambda: clipboard() == CLIPBOARD_MARKER, "Wayland offer available", terminal)
        key(47, 5)       # Ctrl+Shift+physical V
        time.sleep(.25)  # Wayland transfers the clipboard asynchronously.
        key(28)
        wait_for((runtime / "paste").exists, "clipboard delivered to PTY", terminal, timeout=3)
        assert contents("paste") == CLIPBOARD_MARKER, (group, contents("paste"))
        wait_for((runtime / "foreground-ready").exists, "foreground PTY process", terminal)

        key(68, 1)       # Shift+F10: the menu opens on Copy (nothing is selected yet)
        time.sleep(.25)
        snap("02-menu")
        key(108)
        key(108)
        key(28)          # Select all
        time.sleep(.25)
        snap("02-selection")
        key(46, 5)       # Ctrl+Shift+physical C

        def copied_selection():
            text = clipboard()
            return text if TERMINAL_MARKER in text and CLIPBOARD_MARKER in text else None

        copied = wait_for(copied_selection, "Unicode selection copied to Wayland clipboard", terminal)
        assert not (runtime / "interrupted").exists(), "copy interrupted the PTY process"
        key(46, 4)       # Ctrl+physical C without Shift
        wait_for((runtime / "interrupted").exists, "plain Ctrl+C sends SIGINT", terminal)
        (artifacts / "clipboard.txt").write_text(copied)
        return {"physical_A": expected_letter, "tty": tty, "pasted": contents("paste"), "signal": "SIGINT"}


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True, help="Extracted package's usr directory")
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    lib = args.stage.resolve() / "lib/mainline-shell"
    assert not (lib / "desktop_terminal.py").exists(), "the GTK terminal is not installed"
    proof = {group: exercise(lib, args.artifacts.resolve() / group, index, letter)
             for index, (group, letter) in enumerate((("us", "a"), ("ua", "ф")))}
    (args.artifacts / "receipt.json").write_text(json.dumps(proof, ensure_ascii=False, indent=2) + "\n")
    print(json.dumps(proof, ensure_ascii=False))
