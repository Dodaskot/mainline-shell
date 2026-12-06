#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise Files history and context actions on a rotated Wayland output."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import select
import subprocess

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


LEFT_OUTPUT = "HEADLESS-1"
NOTE = "notes with spaces.txt"


def exercise(stage, output):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    documents = home / "Documents"
    (documents / "archive").mkdir(parents=True)
    (documents / "archive/inside.txt").write_text("In the nested directory\n")
    (documents / NOTE).write_text("The file opened by the context menu\n")
    moving = documents / "Move this fixture.txt"
    moving.write_text("Keyboard cut and paste\n")
    (home / "root.txt").touch()
    config = runtime / "config"
    (config / "mainline-shell").mkdir(mode=0o700, parents=True)
    (config / "mainline-shell/settings.json").write_text('{"language":0,"theme":"graphite","animation":5}')
    (config / "user-dirs.dirs").write_text('XDG_DOCUMENTS_DIR="$HOME/Documents"\n')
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

        displays = ((LEFT_OUTPUT, "1920x1080@60Hz", "90", "0,0"),
                    ("HEADLESS-2", "2560x1440@60Hz", "normal", "1080,240"),
                    ("HEADLESS-3", "1920x1080@60Hz", "270", "3640,0"))
        for name, mode, transform, position in displays:
            run("wlr-randr", "--output", name, "--custom-mode", mode, "--transform", transform, "--pos", position)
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

        def node(name, sidebar=False, frame_name=None):
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                for app in children(registry):
                    for frame in children(app):
                        # The PC reader and editor publish their own page names.
                        if frame.get_name() not in ("Files", "Folder path", "Search and filters", "Mainline Shell",
                                                    "Text file", "Edit text", "Text actions", "Window actions"):
                            continue
                        if frame_name and frame.get_name() != frame_name:
                            continue
                        matches = [child for child in children(frame) if child and child.get_name() == name]
                        if matches:
                            return min(matches, key=lambda child: child.get_extents(Atspi.CoordType.WINDOW).x) if sidebar else matches[0]
            except GLib.Error:
                return None

        def named(name):
            return wait_for(lambda: node(name), name, client)

        def focused(name):
            target = node(name)
            return target and target.get_state_set().contains(Atspi.StateType.FOCUSED)

        def window():
            state = json.loads(run(lib / "mainline-desktop-control", "state"))
            return next((w for w in state["windows"] if w["app"] == "org.dodaskot.MainlineShell.Files"), None)

        def pointer_click(x, y, right=False):
            pointer.send(f"move {x} {y} 4720 1920")
            prefix = "right-" if right else ""
            pointer.send(prefix + "press")
            pointer.send(prefix + "release")

        def click(name, right=False, sidebar=False, popup=False):
            target = wait_for(lambda: node(name, sidebar, "Text actions" if popup else None), name, client)
            box = target.get_extents(Atspi.CoordType.WINDOW)
            assert box.width > 0 and box.height > 0, (name, box)
            rect = window()["rect"]
            x = rect["x"] + box.x + box.width // 2
            y = rect["y"] + box.y + box.height // 2
            if popup:
                configured = re.findall(r"xdg_popup#\d+\.configure\((-?\d+), (-?\d+), \d+, \d+\)",
                                        (output / "files-wayland.log").read_text())
                dx, dy = map(int, configured[-1])
                x += dx
                y += dy
            pointer_click(x, y, right)

        def key(code, mods=0, group=0):
            # The virtual-keyboard protocol transmits key and modifier state separately.
            for command in (f"m {mods} {group}", f"k {code} 1", f"k {code} 0", f"m 0 {group}"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ok"

        def capture(name):
            run("grim", "-o", LEFT_OUTPUT, output / (name + ".png"))

        named("root.txt")
        assert window()["output"] == LEFT_OUTPUT
        bounds = window()["rect"]
        pointer_click(bounds["x"] + 160, bounds["y"] + 24, right=True)
        wait_for(lambda: node("Minimize Files", frame_name="Window actions"), "own Files titlebar context", client)
        assert not node("Close", frame_name="Window actions")
        capture("00-caption-context")
        key(1)
        wait_for(lambda: node("Minimize Files", frame_name="Window actions") is None,
                 "dismiss the titlebar menu before the next click", client)
        click("Documents", sidebar=True)
        named(NOTE)
        capture("01-documents")
        for group,language in ((0,"us"),(1,"ua")):
            key(33, 4, group)  # Ctrl+F
            search = wait_for(lambda: node("Search in folder",frame_name="Search and filters"),
                              f"search field from {language} keymap",client)
            assert search.get_role() == Atspi.Role.ENTRY
            capture(f"search-{language}")
            key(1)
            named(NOTE)
            key(38, 4, group)  # Ctrl+L
            path = wait_for(lambda: node("Folder path",frame_name="Folder path"),
                            f"folder path from {language} keymap",client)
            assert path.get_role() == Atspi.Role.ENTRY
            capture(f"path-{language}")
            key(1)
            named(NOTE)
        key(38, 4)
        named("Folder path")
        key(105, 8)
        key(106, 8)
        key(68, 1)
        named("Folder path")
        assert not node("Properties")
        capture("02-dialog-retains-input")
        wait_for(lambda: node("Copy", frame_name="Text actions"), "path field context", client)
        key(1)
        key(1)
        named(NOTE)

        click(f"Actions for {moving.name}")
        click("Select")
        named("Move")
        key(45, 4, 1)  # Ctrl+X while the Ukrainian group is active.
        wait_for(lambda: node("Move") is None, "cut stored the selection", client)
        click("archive")
        key(28)
        named("inside.txt")
        key(47, 4, 1)  # Ctrl+V
        destination = documents / "archive" / moving.name
        wait_for(lambda: destination.exists() and not moving.exists(), "original file moved", client)
        assert destination.read_text() == "Keyboard cut and paste\n"
        capture("ua-cut-and-paste")
        # The file is in place before the helper reports; the transfer's progress, with
        # its Collapse, stays modal until then and would swallow the next click.
        wait_for(lambda: node(moving.name) and node("Collapse") is None, "destination list painted after transfer", client)
        click("Home folder", sidebar=True)
        named("root.txt")
        click("Documents", sidebar=True)
        named(NOTE)

        click("archive")
        key(28)  # Enter opens the selected directory.
        named("inside.txt")
        key(105, 8)  # Alt+Left
        named(NOTE)
        key(105, 8)
        named("root.txt")
        capture("03-back-to-home")
        key(106, 8)  # Alt+Right
        named(NOTE)
        key(106, 8)
        named("inside.txt")
        capture("04-forward-to-archive")
        key(105, 8)
        named(NOTE)

        click(NOTE, right=True)
        named("Properties")
        assert not node("Close")
        capture("05-same-file-right-click")
        click("Copy")
        named(NOTE)
        click("archive")
        key(28)
        nested = named("inside.txt").get_extents(Atspi.CoordType.WINDOW)
        origin = window()["rect"]
        pointer_click(origin["x"] + nested.x + nested.width // 2,
                      origin["y"] + nested.y + nested.height * 4, right=True)
        named("Volumes")
        paste = named("Paste")
        assert paste.get_state_set().contains(Atspi.StateType.ENABLED)
        assert not node("Close")
        capture("05b-folder-context")
        click("Paste")
        duplicate = documents / "archive" / NOTE
        wait_for(duplicate.exists, "context paste copied the file", client)
        assert duplicate.read_text() == (documents / NOTE).read_text()
        wait_for(lambda: node(NOTE) and node("Collapse") is None, "destination list painted after context copy", client)
        key(105, 8)
        wait_for(lambda: node("archive") and not node("inside.txt") and node(NOTE), "returned to Documents", client)
        click(NOTE)
        key(68, 1)  # Shift+F10
        named("Properties")
        wait_for(lambda: focused("Open"), "focused named context action", client)
        capture("06-shift-f10-focused")
        key(1)
        wait_for(lambda: focused(NOTE), "focus restored to the same file", client)
        key(127)  # XKB Menu on the fixture's US keymap.
        wait_for(lambda: focused("Open"), "Menu key activates the same context", client)
        key(28)
        named("Edit text")
        capture("07-enter-opens-text")
        key(105, 8)
        named("Edit text")
        click("Edit text")
        named("Save as")
        key(105, 8)
        named("Save as")
        key(102, 4)  # Ctrl+Home then Shift+Right selects the first character only.
        key(106, 1)
        click("Text", right=True)
        wait_for(lambda: node("Copy", frame_name="Text actions"), "right click exposes document actions", client)
        capture("08-editor-retains-input")
        click("Copy", popup=True)
        wait_for(lambda: re.search(r"wl_data_device#\d+\.selection\(wl_data_offer#",
                                   (output / "files-wayland.log").read_text()),
                 "Copy put the selection on the Wayland clipboard", client)
        marker = (documents / NOTE).read_text()[0]
        key(30, 4)
        click("Text", right=True)
        assert wait_for(lambda: node("Paste", frame_name="Text actions"), "paste on the document menu",
                        client).get_state_set().contains(Atspi.StateType.ENABLED)
        click("Paste", popup=True)
        wait_for(lambda: node("Paste", frame_name="Text actions") is None, "editor menu closes after paste", client)
        wait_for(lambda: Atspi.Text.get_text(named("Text"),0,-1) == marker, "clipboard text replaced the selection", client)
        assert re.search(r"wl_data_source#\d+\.send\(", (output / "files-wayland.log").read_text())
        capture("09-editor-pasted")

    (output / "receipt.json").write_text(json.dumps({
        "scope": "isolated Wayland compositor with three virtual outputs and AT-SPI",
        "output": LEFT_OUTPUT, "rotation": 90, "active_file": NOTE,
        "verified": ["Alt+Left, Alt+Right and nested history", "same-file mouse and keyboard menu",
                     "Shift+F10 and Menu", "Open focus, Escape restores row, Enter opens file",
                     "Ctrl+F and Ctrl+L in US and Ukrainian groups, Ctrl+X/V move in Ukrainian",
                     "right-click file copy and background paste", "document context Copy/Paste via Wayland",
                     "shortcuts preserve active dialog, file viewer and editor"],
    }, indent=2) + "\n")
    print("PASS Files history and keyboard context actions on a rotated Wayland output", flush=True)


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve())
