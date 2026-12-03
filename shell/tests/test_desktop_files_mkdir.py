#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the desktop Files New folder modal and navigation with a Wayland seat."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import select
import subprocess

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


WIDTH, HEIGHT = 1080, 1920


def exercise(stage, artifacts):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    documents, downloads = home / "Documents", home / "Downloads"
    for folder in (documents / "aaa-first", documents / "zzz-last", downloads / "zzz-last"):
        folder.mkdir(parents=True)
    for index in range(70):
        (downloads / f"alpha{index:03}").mkdir()
    config = runtime / "config/mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    (config / "settings.json").write_text('{"theme":"graphite","animation":5,"effects":1}')
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_GPU="0",
               MAINLINE_SHELL_HELPER=str(lib / "desktop.py"), MAINLINE_SHELL_DIRECT="1",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", WLR_HEADLESS_OUTPUTS="1",
               LC_ALL="C.UTF-8", LANGUAGE="en", GTK_USE_PORTAL="0")
    Atspi.init()
    registry = Atspi.get_desktop(0)
    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                                          "Files Wayland socket", compositor)

        def run(*args):
            return subprocess.check_output(args, env=env, timeout=4)

        run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", "1920x1080@60Hz", "--transform", "270")
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ready"
        def children(node):
            node.clear_cache()
            return (node.get_child_at_index(i) for i in range(node.get_child_count()))

        def page(title):
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                return next((frame for app in children(registry) if app for frame in children(app)
                             if frame and frame.get_name() == title), None)
            except GLib.Error:
                return None

        def node(name, title="Files"):
            try:
                frame = page(title)
                return next((item for item in children(frame) if item and item.get_name() == name), None) if frame else None
            except GLib.Error:
                return None

        def focused(name):
            item = node(name)
            return bool(item and item.get_state_set().contains(Atspi.StateType.FOCUSED))

        def focus_name():
            frame = page("Files")
            return next((item.get_name() for item in children(frame) if item and
                         item.get_state_set().contains(Atspi.StateType.FOCUSED)), None) if frame else None

        def path_is(path):
            frame = page("Files")
            return frame and frame.get_description() == path

        def rect():
            state = json.loads(run(lib / "mainline-desktop-control", "state"))
            return next((item["rect"] for item in state["windows"] if item["app"] == "org.dodaskot.MainlineShell.Files"), None)

        def at(name, title="Files", sidebar=False):
            item = wait_for(lambda: node(name, title), name, files)
            if sidebar:
                matches = (entry.get_extents(Atspi.CoordType.WINDOW) for entry in children(page(title))
                           if entry and entry.get_name() == name)
                return min(matches, key=lambda box: box.x)
            return item.get_extents(Atspi.CoordType.WINDOW)

        def click(name, title="Files", sidebar=False):
            box, surface = at(name, title, sidebar), rect()
            print(f"click {name} at x={box.x} y={box.y} in {title}", flush=True)
            pointer.send(f"move {surface['x'] + box.x + box.width // 2} {surface['y'] + box.y + box.height // 2} {WIDTH} {HEIGHT}")
            pointer.send("press")
            pointer.send("release")

        def key(code):
            for command in (f"k {code} 1", f"k {code} 0"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ok"

        def capture(name):
            path = artifacts / (name + ".png")
            run("grim", "-o", "HEADLESS-1", path)
            with Image.open(path) as image:
                return image.convert("RGB")

        def probe(predicate):
            try:
                return bool(wait_for(predicate, "row focus", files, timeout=1.5))
            except RuntimeError:
                return False

        cases = {}
        observed = {}
        for folder, preceding, tag in ((documents, "aaa-first", "short"), (downloads, "alpha069", "paged")):
            files = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "files"],
                                                  dict(env, MAINLINE_SHELL_SIZE="1040x712", WAYLAND_DEBUG="client"),
                                                  artifacts / f"files-{tag}.log"))
            wait_for(lambda: path_is("~") and node("Actions for Documents"), "real Home folder listing", files)
            click(folder.name, sidebar=True)
            if not probe(lambda: path_is(f"~/{folder.name}")):
                capture(f"{tag}-sidebar-open-failed")
                frame = page("Files")
                raise AssertionError(frame.get_description() if frame else "Files frame unavailable")
            frame = rect()
            assert (frame["width"], frame["height"]) == (1040, 712), frame
            close = at("Close window")
            sidebar = at("Home folder", sidebar=True)
            reference = capture(f"{tag}-before")
            click("New folder")
            wait_for(lambda: node("Folder name", "New folder"), "modal field", files)
            modal_close = at("Close window", "New folder")
            mask = (frame["x"] + sidebar.x, frame["y"] + sidebar.y,
                    frame["x"] + sidebar.x + sidebar.width, frame["y"] + sidebar.y + sidebar.height)
            def sidebar_dimmed():
                modal = capture(f"{tag}-modal")
                before = reference.crop(mask).convert("L")
                after = modal.crop(mask).convert("L")
                pixels = ImageChops.subtract(before, after).histogram()
                return sum(pixels[3:]) >= sidebar.width * sidebar.height // 2

            sidebar_scrim = wait_for(sidebar_dimmed, "workspace scrim reaches sidebar", files)
            assert not node("Home folder", "New folder")
            assert at("Folder name", "New folder").height == 40
            assert at("Cancel", "New folder").height == 40
            assert at("Create folder", "New folder").height == 40
            assert rect() == frame and abs(modal_close.x - close.x) <= 2 and modal_close.height == close.height == 40
            assert not any(node(name, "New folder") for name in ("Backspace", "Space", "Enter"))
            for code in (50, 30, 49, 34, 24):  # mango
                key(code)
            field = node("Folder name", "New folder")
            assert Atspi.Text.get_text(field, 0, -1) == "mango"
            click("Create folder", "New folder")
            wait_for(lambda: (folder / "mango").is_dir() and path_is(f"~/{folder.name}"), "folder created on disk", files)
            revealed = probe(lambda: focused("mango"))
            after_create = focus_name()
            capture(f"{tag}-after-create")
            key(103)  # Up
            moved_up = probe(lambda: focused(preceding))
            key(108)  # Down
            moved_down = probe(lambda: focused("mango"))
            after_arrows = focus_name()
            capture(f"{tag}-after-arrows")
            key(28)  # Enter
            entered = probe(lambda: path_is(f"~/{folder.name}/mango"))
            cases[tag] = {"modal_kept_geometry_and_dimmed_sidebar": bool(sidebar_scrim), "no_software_keyboard": True,
                          "focused_new_row": revealed, "up_to_predecessor": moved_up,
                          "down_to_new_row": moved_down, "enter_opens_new_folder": entered}
            observed[tag] = {"after_create_focus": after_create, "after_arrows_focus": after_arrows,
                             "window_open_after_enter": files.poll() is None}
            capture(f"{tag}-after-enter")
            if files.poll() is None:
                files.terminate()
                files.wait(timeout=4)
            wait_for(lambda: rect() is None, "Files has left the display", compositor)

        result = {"scope": "native Wayland on a private 270-degree output and real XDG Files data", "cases": cases,
                  "observed": observed}
        (artifacts / "receipt.json").write_text(json.dumps(result, indent=2) + "\n")
        assert all(all(case.values()) for case in cases.values()), cases
        print("PASS desktop New folder modal, short/paged focus, arrow navigation and Enter")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve())
