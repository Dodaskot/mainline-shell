#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify desktop Files with real files, a private native compositor and Wayland input."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import select
import subprocess
import time

from PIL import Image, ImageChops, ImageDraw

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


COLORS = ((213, 35, 44), (29, 77, 221))
NAMES = ("01-red.png", "02-blue.png", "03-note.txt")
COLLISION = "This name is already in use. Choose another name."


def exercise(stage, output):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    home.mkdir()
    (home / "Empty fixture").mkdir()
    (home / NAMES[2]).write_text("The notes in the private directory\n")
    for name, color in zip(NAMES, COLORS):
        image = Image.new("RGB", (192, 108), color)
        ImageDraw.Draw(image).rectangle((25, 16, 95, 31), fill=(242, 240, 232))
        image.save(home / name)
    config = runtime / "config/mainline-shell"
    config.mkdir(parents=True)
    (config / "settings.json").write_text(json.dumps({"theme": "graphite", "animation": 5, "effects": 1}))
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_GPU="0",
               MAINLINE_SHELL_HELPER=str(lib / "desktop.py"), MAINLINE_SHELL_DIRECT="1",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system",
               MAINLINE_SHELL_IIO_ROOT=str(runtime / "absent-iio"),
               WLR_HEADLESS_OUTPUTS="1", LC_ALL="C.UTF-8", LANGUAGE="en", GTK_USE_PORTAL="0")

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, output / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                                          "native Files output", compositor)
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ready"
        Atspi.init()
        registry = Atspi.get_desktop(0)

        def children(node):
            try:
                node.clear_cache()
                return [node.get_child_at_index(i) for i in range(node.get_child_count())]
            except GLib.Error:
                return []

        def files():
            while GLib.MainContext.default().iteration(False):
                pass
            for app in children(registry):
                if app:
                    for frame in children(app):
                        if frame and frame.get_name() in ("Files", "New folder", "Mainline Shell"):
                            return frame

        def node(name):
            try:
                page = files()
                return next((child for child in children(page) if child and child.get_name() == name), None) if page else None
            except GLib.Error as error:
                if "does not exist" in error.message:
                    return None
                raise

        def page_description(title):
            page = files()
            if page and page.get_name() == title:
                page.clear_cache()
                return page.get_description()

        def window_state():
            state = json.loads(subprocess.check_output([lib / "mainline-desktop-control", "state"], env=env, timeout=3))
            return next((item for item in state["windows"]
                         if item["app"] == "org.dodaskot.MainlineShell.Files" and item["rect"]["width"]), None)

        def rect():
            window = window_state()
            return window["rect"] if window else None

        def at(name):
            item = wait_for(lambda: node(name), name, compositor)
            return item.get_extents(Atspi.CoordType.WINDOW)

        def move(x, y):
            pointer.send(f"move {x} {y} 1280 720")

        def click(name, right=False):
            box, surface = at(name), rect()
            assert box.width > 0 and box.height > 0, (name, box)
            move(surface["x"] + box.x + box.width // 2, surface["y"] + box.y + box.height // 2)
            prefix = "right-" if right else ""
            pointer.send(prefix + "press")
            pointer.send(prefix + "release")

        def key(code, mods=0):
            for command in (f"m {mods} 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ok"

        def capture(name, cursor=False):
            path = output / (name + ".png")
            subprocess.run(["grim", "-l", "1", *(["-c"] if cursor else []), path], env=env, check=True, timeout=4)
            with Image.open(path) as image:
                return image.convert("RGB")

        def counts(name):
            colors = dict((color, count) for count, color in capture(name).getcolors(1280*720))
            return [colors.get(color, 0) for color in COLORS]

        def has_color(name, index):
            values = counts(name)
            return values if values[index] > 1000 and not values[1-index] else None

        def cursor_mask(name, x, y):
            move(x, y)
            time.sleep(.14)
            box = (x - 6, y - 6, x + 36, y + 36)
            clean = capture(name).crop(box)
            drawn = capture(name + "-with-cursor", True).crop(box)
            return ImageChops.difference(clean, drawn).convert("L").point(lambda value: 255 if value > 44 else 0)

        command = [stage / "bin/mainline-shell", "--desktop-page", "files"]
        with process(command, dict(env, MAINLINE_SHELL_SIZE="1120x690", WAYLAND_DEBUG="client"),
                     output / "files.log") as client:
            window = wait_for(rect, "Files Wayland toplevel", client)
            wait_for(lambda: node(NAMES[0]), "real Files directory", client)
            initial = [at(name) for name in NAMES]
            assert all(box.x == initial[0].x for box in initial)
            assert all(node(name) is None for name in ("Apps", "Windows", "Panel"))
            root_mask = cursor_mask("outside", 28, 48)
            inside_mask = cursor_mask("inside", window["x"] + 30, window["y"] + 320)
            assert root_mask.getbbox() and inside_mask.getbbox()
            shared = ImageChops.multiply(root_mask, inside_mask).histogram()[255]
            combined = ImageChops.lighter(root_mask, inside_mask).histogram()[255]
            assert shared / combined > .75, (shared, combined, root_mask.getbbox(), inside_mask.getbbox())
            assert not node("Open")

            click("Details")
            wait_for(lambda: at("Details").width > 0, "details layout", client)
            assert counts("empty-preview") == [0, 0]
            click(NAMES[0])
            red = wait_for(lambda: has_color("table-red", 0), "selected red image", client)
            assert files() and node("Open")
            key(108)  # Down selects the next table row without opening it.
            blue = wait_for(lambda: has_color("table-blue", 1), "keyboard selected blue image", client)
            key(108)
            wait_for(lambda: counts("text-details") == [0, 0], "no stale image for a real text file", client)
            assert files() and node("Open")

            click("Grid")
            wait_for(lambda: node("List"), "switch from table to grid", client)
            cards = [at(name) for name in NAMES]
            assert len({card.x for card in cards}) > 1
            click(NAMES[0])
            grid_red = wait_for(lambda: has_color("grid-red", 0), "grid selected image", client)
            caption = at("Close window").x
            click(NAMES[0], right=True)
            wait_for(lambda: node("Properties"), "native right-click file actions", client)
            assert abs(at("Close window").x - caption) <= 2
            capture("right-click")
            key(1)  # Escape
            wait_for(lambda: node("List"), "dismiss context menu", client)
            key(68, 1)  # Shift+F10
            wait_for(lambda: node("Properties"), "keyboard opens file context", client)
            key(1)
            wait_for(lambda: node("List"), "dismiss keyboard context", client)
            click("Details")
            wait_for(lambda: not node("Open") and counts("hidden-preview") == [0, 0],
                     "independent preview toggle", client)
            click("Details")
            wait_for(lambda: has_color("grid-restored", 0), "restored current selection", client)

            click("Empty fixture")
            key(28)  # Enter opens the selected folder; simple click only selected it.
            wait_for(lambda: files() and not node(NAMES[0]) and not node("Open"),
                     "empty real folder without old selection", client)
            assert counts("empty-folder") == [0, 0]
            click("New folder")
            wait_for(lambda: node("Folder name"), "desktop new folder field", client)
            assert abs(at("Close window").x - caption) <= 2
            capture("new-folder-dialog")
            key(16)  # q
            key(30)  # a
            click("Create folder")
            wait_for(lambda: node("qa"), "native keyboard creates the folder", client)
            key(105, 8)  # Alt+Left
            wait_for(lambda: node(NAMES[0]), "keyboard returns to the previous folder", client)

            documents = home / "Documents"
            existing = documents / "existing"
            existing.mkdir(parents=True)
            (existing / "marker.txt").write_text("Existing folder marker\n")
            click("Documents")
            wait_for(lambda: page_description("Files") == "~/Documents", "open Documents", client)
            click("Maximize")
            wait_for(lambda: rect() and rect()["width"] == 1280, "maximized Files", client)
            workspace = rect()
            click("New folder")
            wait_for(lambda: node("Folder name"), "folder name field in Documents", client)
            for code in (18, 45, 23, 31, 20, 23, 49, 34):  # existing
                key(code)
            click("Create folder")
            wait_for(lambda: page_description("New folder") == COLLISION, "inline duplicate folder feedback", client)
            assert Atspi.Text.get_text(node("Folder name"), 0, -1) == "existing"
            assert rect() == workspace and node("Cancel") and node("Create folder")
            assert (existing / "marker.txt").read_text() == "Existing folder marker\n"
            capture("existing-folder-inline-error")
            key(3)  # Append 2 to the preserved name.
            wait_for(lambda: page_description("New folder") == "", "feedback clears for the edited name", client)
            assert Atspi.Text.get_text(node("Folder name"), 0, -1) == "existing2"
            click("Create folder")
            wait_for(lambda: node("existing2"), "create the corrected name in Documents", client)
            assert (documents / "existing2").is_dir()
            capture("corrected-folder-created")

            assert not node("late")
            click("New folder")
            wait_for(lambda: node("Folder name"), "new dialog starts with no collision", client)
            assert page_description("New folder") == ""
            for code in (38, 30, 20, 18):  # late
                key(code)
            late = documents / "late"
            late.mkdir()
            (late / "marker.txt").write_text("Concurrent creator's marker\n")
            click("Create folder")
            wait_for(lambda: page_description("New folder") == COLLISION, "late backend collision", client)
            assert Atspi.Text.get_text(node("Folder name"), 0, -1) == "late"
            assert (late / "marker.txt").read_text() == "Concurrent creator's marker\n"
            click("Cancel")
            wait_for(lambda: page_description("Files") == "~/Documents", "cancel returns to Documents", client)

            click("Restore size")
            wait_for(lambda: rect() == window, "original floating Files bounds", client)
            click("Home folder")
            wait_for(lambda: node(NAMES[0]), "picture in the home folder", client)
            click(NAMES[0])
            key(28)
            wait_for(lambda: node("Full screen"), "native photo viewer", client)
            click("Full screen")
            wait_for(lambda: window_state()["fullscreen"] and rect()["width"] == 1280 and node("Exit full screen"),
                     "fullscreen photo viewport", client)
            assert not node("Close window")

            def picture_fills_output():
                image = capture("photo-fullscreen")
                delta = ImageChops.difference(image, Image.new("RGB", image.size, COLORS[0]))
                bounds = delta.convert("L").point(lambda value: 255 if value == 0 else 0).getbbox()
                return bounds if bounds and bounds[2]-bounds[0] >= 1276 and bounds[3]-bounds[1] >= 716 else None

            picture = wait_for(picture_fills_output, "decoded picture fits the fullscreen output", client)
            assert (at("Exit full screen").width, at("Exit full screen").height) == (40, 40)
            key(1)
            wait_for(lambda: rect() == window and node("Close window"), "floating photo and caption restored", client)
            capture("photo-restored")

        with process(command, dict(env, MAINLINE_SHELL_SIZE="580x650"), output / "narrow.log") as client:
            wait_for(lambda: rect() and rect()["width"] == 580 and node(NAMES[0]), "narrow Files", client)
            assert node("Grid") and not node("Details")
            assert counts("narrow-table") == [0, 0]
        result = {"native_cursor_overlap": shared / combined, "table_thumbnail_pixels": [red, blue],
                  "grid_thumbnail_pixels": grid_red, "text_has_no_thumbnail": True,
                  "empty_folder_has_no_selection": True, "right_click": True,
                  "keyboard_select_and_open": True, "narrow_workspace": True,
                  "desktop_dialog_and_context_keep_caption": True,
                  "folder_collision_keeps_name_and_can_retry": True,
                  "folder_created_after_listing_keeps_existing_content": True,
                  "fullscreen_photo_bounds": picture}
        (output / "receipt.json").write_text(json.dumps(result, indent=2) + "\n")
        print(json.dumps(result), flush=True)


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True, help="staged prefix, e.g. /tmp/stage/usr")
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve())
