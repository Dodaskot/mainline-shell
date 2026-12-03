#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compile and apply synthetic bindings to a private Mainline Wayland compositor."""

import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "shell" / "session"))
from desktop_bindings import config_quote
from desktop_native_bindings import NativeImporter, apply_native, native_profile_path, shortcut_labels


CONTROL = ROOT / "compositor" / "mainline-desktop-control"
COMPOSITOR = ROOT / "compositor" / "mainline-compositor"
LOGO = 64
CTRL = 4
GTK_CLIENT = """
import gi
from pathlib import Path
import sys
gi.require_version("Gtk", "3.0")
from gi.repository import Gtk
window = Gtk.Window(title=sys.argv[1])
window.set_default_size(360, 240)
def press(_, event):
    with Path(sys.argv[2]).open("a") as log:
        print(event.hardware_keycode, file=log)
window.connect("key-press-event", press)
window.connect("destroy", Gtk.main_quit)
window.show_all()
Gtk.main()
"""
GTK_INHIBITOR = """
import gi
from pathlib import Path
import sys
gi.require_version("Gtk", "4.0")
from gi.repository import GLib, Gtk
window = Gtk.Window(title="Inhibitor")
window.set_default_size(360, 240)
window.present()
surface = window.get_surface()
def active(*_):
    if surface.get_property("shortcuts-inhibited"):
        Path(sys.argv[1]).touch()
surface.connect("notify::shortcuts-inhibited", active)
surface.inhibit_system_shortcuts(None)
GLib.MainLoop().run()
"""


def wait_for(predicate, description):
    for _ in range(150):
        result = predicate()
        if result:
            return result
        time.sleep(0.02)
    raise AssertionError(f"Timed out waiting for {description}")


def build_input(path):
    xml = ROOT / "ui" / "wayland-protocols" / "virtual-keyboard-unstable-v1.xml"
    header = path / "virtual-keyboard-unstable-v1.client.h"
    code = path / "virtual-keyboard-unstable-v1.c"
    for mode, target in (("client-header", header), ("private-code", code)):
        subprocess.run(["wayland-scanner", mode, xml, target], check=True)
    flags = subprocess.check_output(["pkg-config", "--cflags", "--libs", "wayland-client", "xkbcommon"], text=True).split()
    binary = path / "test-input"
    subprocess.run(["cc", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
                    f"-I{path}", ROOT / "compositor/test-bindings-input.c", code, *flags, "-o", binary], check=True)
    return binary


def fixture(directory):
    def marker(name):
        script = "from pathlib import Path; import sys; f=Path(sys.argv[1]).open('a'); f.write('x'); f.close()"
        return shlex.join([sys.executable, "-c", script, str(directory / name)])

    includes = directory / "with spaces"
    includes.mkdir()
    (includes / "10.conf").write_text(f"bindsym Mod4+F1 exec {marker('overwritten')}\n")
    (includes / "mode.conf").write_text(f"bindsym --no-repeat h exec {marker('mode')}\n")
    tool = includes / "launch tool"
    tool.write_text('#!/bin/sh\nprintf "%s\\n" "$1" > "$2"\n')
    tool.chmod(0o700)

    def argv(value, name):
        return shlex.join([str(tool), value, str(directory / name)])

    payload = "drun,run"
    quoted_command = config_quote(argv(payload, "quoted-argv"))
    literal_payload = "text & ${VALUE} and 'quotes';"
    source = directory / "input.conf"
    source.write_text(f"""\
set $mod Mod4
include "with spaces/10*.conf"
include $(touch {directory / "dynamic"})
exec {marker("autostart")}
bindsym --no-repeat $mod+F1 exec {marker("winner")}
bindsym --no-repeat $mod+F2 exec {marker("normal-dispatch")}
bindsym --inhibited --no-repeat $mod+F2 exec {marker("inhibited-dispatch")}
bindcode --release $mod+69 exec {marker("release")}
bindsym $mod+F4 exec {marker("repeats")}
bindsym --no-repeat --to-code $mod+a exec {marker("physical")}
bindsym --no-repeat $mod+Group2+Cyrillic_ef exec {marker("group")}
bindsym --no-repeat $mod+q exec {marker("repeat")}
bindsym $mod+F6 mode "test resize" # inline comment
bindsym $mod+F7 move right 40 px, \\
    resize grow width 40 px or 20 ppt
bindsym $mod+F8 fullscreen toggle
bindsym $mod+F9 focus prev
bindsym $mod+F10 move window to output right
bindsym $mod+F11 kill
bindsym $mod+F12 mainline dock
bindsym $mod+Page_Up workspace number "7:Checks"
bindsym $mod+Page_Down move container to workspace number "7:Checks"
bindsym $mod+d nop
bindsym $mod+F5 layout tabbed
bindsym --locked $mod+F5 nop
bindsym --input-device=0:0:other $mod+F1 exec {marker("wrong-device")}
bindsym $mod+Home [app_id="x;y"] focus
bindsym $mod+End exec echo $(touch {directory / "substitution"})
bindcode $mod+191 exec {quoted_command}
bindcode $mod+192 exec --no-startup-id {argv(literal_payload, "chain-first")}&&{argv("next", "chain-second")}
bindcode $mod+193 exec {argv("ran", "chain-before-failure")} && false && {argv("wrong", "after-failure")}
bindcode $mod+194 exec {argv("wrong", "unsupported-chain")} && xrandr --auto
mode "test resize" {{
    include "with spaces/mode.conf"
    bindsym Escape mode default
}}
""")
    imported = NativeImporter().import_files((("i3", source),))
    categories = [item.code for item in imported.diagnostics]
    assert categories.count("unsupported") == 5 and categories.count("dynamic_include") == 1, categories
    conflicts = [item for item in imported.diagnostics if item.code == "conflict"]
    assert len(conflicts) == 1 and conflicts[0].detail.endswith("10.conf:1")
    assert shortcut_labels(imported.document())["dock"] == "Mod4+F12"
    reopened = NativeImporter().from_text(imported.render())
    assert not [item for item in reopened.diagnostics if item.code == "unsupported"]
    assert [entry["actions"] for entry in reopened.document()["bindings"]] == [
        entry["actions"] for entry in imported.document()["bindings"]]
    quoted = next(entry for entry in imported.document()["bindings"] if entry["key"] == 191)
    assert quoted["actions"][0]["argv"] == [str(tool), payload, str(directory / "quoted-argv")]
    assert not any((directory / name).exists() for name in ("autostart", "dynamic", "substitution", "winner"))
    return imported


def check_keysym_aliases(directory):
    included = directory / "aliases.conf"
    included.write_text("bindsym Mod4+Page_Up workspace 2\n"
                        "bindsym --to-code Mod4+Page_Down workspace 2\n")
    source = directory / "aliases.sway"
    source.write_text('include "aliases.conf"\n'
                      'bindsym Mod4+Prior workspace 3\n'
                      'bindsym --to-code Mod4+Next workspace 3\n'
                      'bindsym Mod4+Group2+Page_Up workspace 4\n'
                      'bindcode Mod4+112 workspace 4\n')
    imported = NativeImporter().import_files((("sway", source),))
    assert [(item.path, item.line, item.code, item.detail) for item in imported.diagnostics] == [
        (source, 2, "conflict", f"{included}:1"),
        (source, 3, "conflict", f"{included}:2"),
    ]
    assert [(row["kind"], row["key"], row["group"], row["actions"][0]["amount"])
            for row in imported.document()["bindings"]] == [
        ("symbol", "Prior", 0, 3), ("physical-symbol", "Next", 0, 3),
        ("symbol", "Page_Up", 2, 4), ("code", 112, 0, 4),
    ]


def run():
    with tempfile.TemporaryDirectory(prefix="mainline-native-binding-test.") as work:
        directory = Path(work)
        runtime = directory / "runtime"
        runtime.mkdir(mode=0o700)
        os.environ.update(XDG_RUNTIME_DIR=str(runtime), XDG_CONFIG_HOME=str(directory / "config"),
                          WLR_HEADLESS_OUTPUTS="2", GDK_BACKEND="wayland", NO_AT_BRIDGE="1",
                          GSK_RENDERER="cairo", GTK_A11Y="none",
                          DBUS_SESSION_BUS_ADDRESS="unix:path=/nonexistent/mainline-binding-test")
        for variable in ("WAYLAND_DISPLAY", "DISPLAY", "SWAYSOCK", "I3SOCK", "MAINLINE_SHELL_SESSION_PROFILE"):
            os.environ.pop(variable, None)

        check_keysym_aliases(directory)
        input_client = build_input(directory)
        imported = fixture(directory)
        log_path = directory / "compositor.log"

        def start():
            with log_path.open("a") as log:
                running = subprocess.Popen([COMPOSITOR, "--headless-test"], stdout=log, stderr=log)
            def socket():
                assert running.poll() is None, log_path.read_text()
                return next((path for path in runtime.glob("wayland-*") if path.is_socket()), None)
            display = wait_for(socket, "private Wayland socket")
            os.environ["WAYLAND_DISPLAY"] = str(display)
            return running

        def control(*args):
            return json.loads(subprocess.check_output([CONTROL, *args], text=True, timeout=3))

        compositor = start()
        clients = []
        keyboard = None
        try:
            apply_native(CONTROL, imported, apply=False)
            saved = native_profile_path()
            assert not saved.exists() and not (directory / "winner").exists()
            apply_native(CONTROL, imported)
            baseline = saved.read_bytes()
            assert saved.stat().st_mode & 0o777 == 0o600 and not (directory / "winner").exists()
            assert not any((directory / name).exists() for name in (
                "quoted-argv", "chain-first", "chain-second", "chain-before-failure", "after-failure", "unsupported-chain"))

            keyboard = subprocess.Popen([input_client], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
            assert keyboard.stdout.readline().strip() == "ready"

            def send(command):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert keyboard.stdout.readline().strip() == "ok"

            def modifiers(mask=0, group=0):
                send(f"m {mask} {group}")

            def push(code):
                send(f"k {code} 1")
                send(f"k {code} 0")

            def triggered(name, count=1):
                return wait_for(lambda: (directory / name).exists() and (directory / name).stat().st_size >= count, name)

            modifiers(LOGO)
            push(183)  # Imported F13 bindcode for a whole quoted command.
            triggered("quoted-argv")
            assert (directory / "quoted-argv").read_text() == "drun,run\n"
            push(184)  # Imported F14 executes a literal && chain at activation.
            triggered("chain-second")
            assert (directory / "chain-first").read_text() == "text & ${VALUE} and 'quotes';\n"
            assert (directory / "chain-second").read_text() == "next\n"
            push(185)
            triggered("chain-before-failure")
            push(186)
            assert not (directory / "after-failure").exists() and not (directory / "unsupported-chain").exists()
            push(59)  # F1
            triggered("winner")
            assert not (directory / "wrong-device").exists() and not (directory / "overwritten").exists()
            push(60)  # F2 chooses the regular binding without an inhibitor.
            triggered("normal-dispatch")
            assert not (directory / "inhibited-dispatch").exists()
            send("k 61 1")  # F3, release-only bindcode.
            assert not (directory / "release").exists()
            modifiers()
            send("k 61 0")
            triggered("release")

            modifiers(LOGO)
            push(30)  # Physical A in English.
            triggered("physical")
            modifiers(LOGO, 1)
            push(30)  # Group 2 has priority on the same physical key.
            triggered("group")
            assert (directory / "physical").read_text() == "x"
            push(55)  # No synthetic binding on this key.
            modifiers(LOGO, 0)
            send("k 16 1")
            triggered("repeat")
            time.sleep(0.78)
            send("k 16 0")
            assert (directory / "repeat").read_text() == "x"
            send("k 62 1")
            triggered("repeats", 2)
            send("k 62 0")
            time.sleep(0.1)
            stopped = (directory / "repeats").read_text()
            time.sleep(0.1)
            assert stopped == (directory / "repeats").read_text()

            push(64)  # F6 enters the mode.
            modifiers()
            push(35)  # h
            triggered("mode")
            push(1)   # Escape returns to default.
            push(35)
            assert (directory / "mode").read_text() == "x"

            def launch(title):
                event_log = directory / f"{title}.keys"
                client = subprocess.Popen([sys.executable, "-c", GTK_CLIENT, title, event_log], stderr=subprocess.DEVNULL)
                clients.append(client)
                wait_for(lambda: any(w["title"] == title for w in control("state")["windows"]), title)
                return event_log

            launch("First")
            keys = launch("Second")
            def focused():
                return next((w for w in control("state")["windows"] if w["focused"]), None)
            initial = wait_for(focused, "mapped GTK focus")
            assert initial["title"] == "Second"
            modifiers(CTRL)
            for code in (46, 47, 17):  # Ctrl+C / V / W must reach the client.
                push(code)
            wait_for(lambda: keys.exists() and len(keys.read_text().splitlines()) == 3, "client Ctrl shortcuts")
            assert keys.read_text().splitlines() == ["54", "55", "25"]

            modifiers(LOGO)
            push(65)   # F7 executes both move and resize.
            wait_for(lambda: focused()["rect"]["width"] > initial["rect"]["width"], "native resize")
            assert focused()["rect"]["x"] == initial["rect"]["x"] + 40
            push(66)
            wait_for(lambda: focused()["fullscreen"], "fullscreen on")
            assert sum(w["fullscreen"] for w in control("state")["windows"]) == 1
            push(66)
            wait_for(lambda: not focused()["fullscreen"], "fullscreen off")
            push(67)
            wait_for(lambda: focused()["title"] == "First", "stable focus previous")
            origin = focused()["output"]
            push(68)
            wait_for(lambda: focused()["output"] != origin, "move to adjacent output")
            push(87)
            wait_for(lambda: len(control("state")["windows"]) == 1, "native close")

            kept = control("state")["windows"][0]
            assert kept["workspace"] == 1 and kept["workspace_active"]
            subprocess.run([CONTROL, "window", str(kept["id"]), "focus"], check=True)
            wait_for(focused, "focus the window on the other output")
            push(109)  # Imported Page_Down moves the focused window to workspace 7.
            wait_for(lambda: control("state")["windows"][0]["workspace"] == 7, "imported workspace move")
            assert not control("state")["windows"][0]["workspace_active"] and focused() is None
            push(104)  # Imported Page_Up selects the numbered workspace on that output.
            wait_for(lambda: focused() and focused()["workspace"] == 7, "imported workspace selection")
            subprocess.run([CONTROL, "move-workspace", str(kept["id"]), "1"], check=True)
            subprocess.run([CONTROL, "workspace", kept["output"], "1"], check=True)
            wait_for(lambda: focused() and focused()["workspace"] == 1, "typed workspace API")

            inhibitor = subprocess.Popen([sys.executable, "-c", GTK_INHIBITOR, directory / "inhibitor-active"])
            clients.append(inhibitor)
            wait_for(lambda: (directory / "inhibitor-active").exists(), "focused client's shortcut inhibitor")
            push(60)
            triggered("inhibited-dispatch")
            push(59)
            assert (directory / "winner").read_text() == "x"
            assert (directory / "normal-dispatch").read_text() == "x"
            inhibitor.terminate()
            inhibitor.wait(timeout=3)
            wait_for(lambda: all(w["title"] != "Inhibitor" for w in control("state")["windows"]), "inhibitor exit")

            broken = NativeImporter().from_text("bindsym Mod4+UnrecognizedKeysym nop\n")
            try:
                apply_native(CONTROL, broken)
                raise AssertionError("Invalid compiled profile was accepted")
            except ValueError as error:
                assert "Unknown XKB keysym" in str(error)
            assert saved.read_bytes() == baseline
            push(59)
            triggered("winner", 2)

            # A failed atomic rename must leave the live profile in service.
            backup = saved.with_suffix(".backup")
            saved.replace(backup)
            saved.mkdir()
            try:
                apply_native(CONTROL, NativeImporter().from_text("bindsym Mod4+F1 nop\n"))
                raise AssertionError("Profile persistence failure was ignored")
            except ValueError as error:
                assert "Could not save" in str(error)
            finally:
                saved.rmdir()
                backup.replace(saved)
            push(59)
            triggered("winner", 3)
            assert saved.read_bytes() == baseline
            send("k 61 1")
            apply_native(CONTROL, imported)
            send("k 61 0")
            assert (directory / "release").read_text() == "x"
            assert not any((directory / name).exists() for name in ("autostart", "dynamic", "substitution"))

            keyboard.stdin.close()
            assert keyboard.wait(timeout=3) == 0
            keyboard = None
            compositor.terminate()
            assert compositor.wait(timeout=4) == 0
            # The applied profile survives restart, but startup executes no argv.
            compositor = start()
            assert (directory / "winner").read_text() == "xxx"
            keyboard = subprocess.Popen([input_client], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
            assert keyboard.stdout.readline().strip() == "ready"
            modifiers(LOGO)
            push(59)
            triggered("winner", 4)
        finally:
            if keyboard is not None:
                keyboard.stdin.close()
                keyboard.wait(timeout=3)
            for client in clients:
                if client.poll() is None:
                    client.terminate()
                client.wait(timeout=3)
            compositor.terminate()
            compositor.wait(timeout=5)
        print("PASS native import isolation, input dispatch, inhibitors, window actions, Ctrl pass-through, rollback and restart")


if __name__ == "__main__":
    run()
