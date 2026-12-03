#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive desktop Files backward history from its visible and mouse Back actions."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import select
import subprocess

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


LEFT_OUTPUT = "HEADLESS-1"
DOCUMENT = "documents-only.txt"
DOWNLOAD = "downloads-only.txt"


def exercise(stage, output):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    documents = home / "Documents"
    downloads = home / "Downloads"
    documents.mkdir(parents=True)
    downloads.mkdir()
    (documents / DOCUMENT).touch()
    (downloads / DOWNLOAD).touch()
    (home / "root.txt").touch()
    config = runtime / "config"
    (config / "mainline-shell").mkdir(mode=0o700, parents=True)
    (config / "mainline-shell/settings.json").write_text('{"language":0,"theme":"graphite","animation":5}')
    (config / "user-dirs.dirs").write_text('XDG_DOCUMENTS_DIR="$HOME/Documents"\nXDG_DOWNLOAD_DIR="$HOME/Downloads"\n')
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_GPU="0",
               MAINLINE_SHELL_HELPER=str(lib / "desktop.py"), WLR_HEADLESS_OUTPUTS="3", XKB_DEFAULT_LAYOUT="us",
               MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", LC_ALL="C.UTF-8", GTK_USE_PORTAL="0")

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test", "--",
                                                 lib / "native-session-start"], env, output / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                                          "three-output compositor", compositor)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=6)

        displays = ((LEFT_OUTPUT, "2400x1350@60Hz", "90", "1.25", "0,0"),
                    ("HEADLESS-2", "2560x1440@60Hz", "normal", "1", "1080,240"),
                    ("HEADLESS-3", "1920x1080@60Hz", "270", "1", "3640,0"))
        for name, mode, transform, scale, position in displays:
            run("wlr-randr", "--output", name, "--custom-mode", mode, "--transform", transform,
                "--scale", scale, "--pos", position)
        run(lib / "mainline-desktop-control", "focus-output", LEFT_OUTPUT)

        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ready"
        client = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "files"],
                                              dict(env, MAINLINE_SHELL_SIZE="1020x900", WAYLAND_DEBUG="client"),
                                              output / "files-wayland.log"))
        Atspi.init()
        registry = Atspi.get_desktop(0)

        def children(node):
            node.clear_cache()
            return [node.get_child_at_index(i) for i in range(node.get_child_count())]

        def node(name, sidebar=False):
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                for app in children(registry):
                    for frame in children(app):
                        if frame.get_name() not in ("Files", "Folder path", "Mainline Shell"):
                            continue
                        matches = [child for child in children(frame) if child and child.get_name() == name]
                        if matches:
                            return min(matches, key=lambda child: child.get_extents(Atspi.CoordType.WINDOW).x) if sidebar else matches[0]
            except GLib.Error:
                return None

        def named(name):
            return wait_for(lambda: node(name), name, client)

        def window():
            state = json.loads(run(lib / "mainline-desktop-control", "state"))
            return next((w for w in state["windows"] if w["app"] == "org.dodaskot.MainlineShell.Files"), None)

        def move_to(name, sidebar=False):
            target = wait_for(lambda: node(name, sidebar), name, client)
            box = target.get_extents(Atspi.CoordType.WINDOW)
            assert box.width > 0 and box.height > 0, (name, box)
            rect = window()["rect"]
            x = rect["x"] + box.x + box.width // 2
            y = rect["y"] + box.y + box.height // 2
            pointer.send(f"move {x} {y} 4720 1920")

        def click(name, button="", sidebar=False):
            move_to(name, sidebar)
            prefix = f"{button}-" if button else ""
            pointer.send(prefix + "press")
            pointer.send(prefix + "release")

        def key(code, mods=0):
            # The virtual-keyboard protocol transmits key and modifier state separately.
            for command in (f"m {mods} 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ok"

        def capture(name):
            run("grim", "-o", LEFT_OUTPUT, output / (name + ".png"))

        named("root.txt")
        assert window()["output"] == LEFT_OUTPUT
        initial_back = named("Back").get_state_set().contains(Atspi.StateType.ENABLED)
        click("Documents", sidebar=True)
        named(DOCUMENT)
        click("Downloads", sidebar=True)
        named(DOWNLOAD)
        capture("01-downloads")
        click("Back")
        previous = wait_for(lambda: next((name for name in (DOCUMENT, "root.txt") if node(name)), None),
                            "history or parent result after clicking Back", client)
        capture("02-visible-back-result")
        (output / "first-back.json").write_text(json.dumps({"expected": DOCUMENT, "observed": previous,
                                                           "window": window()}, indent=2) + "\n")
        assert previous == DOCUMENT, ("visible Back follows history across sibling folders", previous)

        key(106, 8)  # Alt+Right preserves the forward entry after the toolbar Back.
        named(DOWNLOAD)
        click(DOWNLOAD, button="back")
        named(DOCUMENT)
        capture("03-side-button-back")

        key(106, 8)
        named(DOWNLOAD)
        click("Edit folder path")
        named("Cancel")
        click("Cancel", button="back")
        named(DOWNLOAD)
        assert not node("Cancel"), "Back must close the dialog without moving to its history entry"
        capture("04-side-button-cancels-dialog")

        key(105, 8)  # Alt+Left uses the same history through both entries.
        named(DOCUMENT)
        key(105, 8)
        named("root.txt")
        assert not initial_back
        assert not named("Back").get_state_set().contains(Atspi.StateType.ENABLED)
        click("root.txt", button="back")
        named("root.txt")
        assert not node(DOCUMENT) and not node(DOWNLOAD)
        capture("05-no-earlier-history")
        (output / "receipt.json").write_text(json.dumps({
            "output": LEFT_OUTPUT, "transform": 90, "scale": 1.25,
            "toolbar_back": DOCUMENT, "mouse_side_back": DOCUMENT, "forward": DOWNLOAD,
            "side_button_cancels_modal": True, "back_disabled_at_start": True,
        }, indent=2) + "\n")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve())
