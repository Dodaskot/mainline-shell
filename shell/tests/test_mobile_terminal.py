#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive the installed mobile Terminal through Home, a PTY resize and a Wayland clipboard."""
import argparse
from contextlib import ExitStack
import csv
import io
import json
import os
from pathlib import Path
import select
import signal
import subprocess
import tempfile
import time

from PIL import Image

import ocr_text
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for

TERMINAL_ID = "org.dodaskot.MainlineShell.MobileTerminal"
MARKER = "PTY • Єнот 42"
TUI = r'''
import json
import os
from pathlib import Path
import select
import signal
import sys
import termios
import tty

result = Path(sys.argv[1])
events = []
received = bytearray()

def write_state(event):
    size = os.get_terminal_size(0)
    if event:
        events.append({"signal": event, "rows": size.lines, "columns": size.columns})
    payload = {"uid": os.getuid(), "pid": os.getpid(), "tty": os.ttyname(0),
               "term": os.environ.get("TERM"), "sizes": events, "received": received.hex()}
    staging = result.with_suffix(".tmp")
    staging.write_text(json.dumps(payload))
    staging.replace(result)

resize_read, resize_write = os.pipe2(os.O_NONBLOCK | os.O_CLOEXEC)
signal.signal(signal.SIGWINCH, lambda *_: None)
signal.set_wakeup_fd(resize_write)
previous = termios.tcgetattr(0)
tty.setraw(0)
try:
    sys.stdout.write("\x1b[?1049h\x1b[?1h\x1b[2J\x1b[H\x1b[36mPTY • Єнот 42\x1b[0m")
    sys.stdout.flush()
    write_state("start")
    while True:
        readable, _, _ = select.select([0, resize_read], [], [])
        if resize_read in readable:
            os.read(resize_read, 4096)
            write_state("SIGWINCH")
        if 0 in readable:
            data = os.read(0, 64)
            if not data or data == b"q":
                break
            received.extend(data)
            write_state(None)
finally:
    signal.set_wakeup_fd(-1)
    os.close(resize_write)
    os.close(resize_read)
    sys.stdout.write("\x1b[?1l\x1b[?1049l")
    sys.stdout.flush()
    termios.tcsetattr(0, termios.TCSANOW, previous)
'''


class TerminalAccessibility:
    """AT-SPI view of the terminal client on the bus the mobile launcher gave its renderer."""

    BUS_VARIABLES = ("DBUS_SESSION_BUS_ADDRESS", "AT_SPI_BUS_ADDRESS")

    def __init__(self, renderer, client, session):
        import gi
        gi.require_version("Atspi", "2.0")
        from gi.repository import Atspi, GLib

        self.Atspi, self.GLib, self.client, self.session = Atspi, GLib, client, session
        prefix = b"DBUS_SESSION_BUS_ADDRESS="
        address = next(value[len(prefix):] for value in Path(f"/proc/{renderer}/environ").read_bytes().split(b"\0")
                       if value.startswith(prefix))
        self.previous = {key: os.environ.pop(key) for key in self.BUS_VARIABLES if key in os.environ}
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = os.fsdecode(address)
        Atspi.init()

    def close(self):
        self.Atspi.exit()
        for key in self.BUS_VARIABLES:
            os.environ.pop(key, None)
        os.environ.update(self.previous)

    def _children(self, node):
        node.clear_cache()
        for index in range(node.get_child_count()):
            child = node.get_child_at_index(index)
            if child is not None:
                yield child

    def _button(self, node, name):
        if node.get_role() == self.Atspi.Role.PUSH_BUTTON and node.get_name() == name:
            return node
        for child in self._children(node):
            if found := self._button(child, name):
                return found
        return None

    def button(self, name, minimum=1):
        """Wait for the showing push button called name; return its extents in window coordinates."""
        def bounds():
            while self.GLib.MainContext.default().iteration(False):
                pass
            try:
                for app in self._children(self.Atspi.get_desktop(0)):
                    if app.get_process_id() != self.client:
                        continue
                    target = self._button(app, name)
                    if target and target.get_state_set().contains(self.Atspi.StateType.SHOWING):
                        rect = target.get_extents(self.Atspi.CoordType.WINDOW)
                        if rect.width >= minimum and rect.height >= minimum:
                            return rect.x, rect.y, rect.width, rect.height
            except self.GLib.Error:
                return None
            return None

        return wait_for(bounds, f"visible accessible {name} touch control", self.session)


def exercise(stage, control, result):
    with tempfile.TemporaryDirectory(prefix="ml-mob-vte.", dir="/tmp") as name, ExitStack() as stack:
        work = Path(name)
        env = os.environ.copy()
        for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK", "DBUS_SESSION_BUS_ADDRESS"):
            env.pop(key, None)
        for key in ("HOME", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"):
            directory = work / key.lower()
            directory.mkdir(mode=0o700)
            env[key] = str(directory)
        env.update(MAINLINE_SHELL_LIBDIR=str(stage / "lib/mainline-shell"), MAINLINE_SHELL_MOBILE_SCALE="2",
                   LANG="C.UTF-8", LC_ALL="C.UTF-8", GIO_USE_VFS="local", GDK_BACKEND="wayland",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={work}/absent-system", GTK_USE_PORTAL="0")
        settings = Path(env["XDG_CONFIG_HOME"]) / "mainline-shell"
        settings.mkdir(mode=0o700)
        (settings / "settings.json").write_text(json.dumps({"theme": "daylight", "effects": 2, "language": 0}))
        session = stack.enter_context(process([stage / "bin/mainline-shell-mobile", "--headless-test"], env,
                                              result / "session.log"))
        runtime = Path(env["XDG_RUNTIME_DIR"])
        display = wait_for(lambda: next((path for path in runtime.glob("ml-mobile.*/wayland-*") if path.is_socket()), None),
                           "private mobile Wayland display", session)
        env.update(XDG_RUNTIME_DIR=str(display.parent), WAYLAND_DISPLAY=display.name)
        state_dir = display.parent / "mainline-shell"
        endpoint = wait_for(lambda: next(state_dir.glob("mobile-*.sock"), None), "mobile control socket", session)
        renderer = wait_for(lambda: int((state_dir / "shell.pid").read_text()) if (state_dir / "shell.pid").exists() else None,
                            "mobile renderer", session)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=5)

        def state():
            return json.loads(run(control, "state"))

        def terminal():
            return next((window for window in state()["windows"] if window["app"] == TERMINAL_ID), None)

        def screen(label):
            path = result / (label + ".png")
            run("grim", path)
            (result / (label + ".state.json")).write_text(json.dumps(state(), indent=2))
            trace = work / "pty.json"
            if trace.exists():
                (result / (label + ".pty.json")).write_text(trace.read_text())
            return path

        def ocr(path, crop=None, psm="11"):
            """Tesseract words of a frame, or of a 2x crop of it, with centres in layout coordinates."""
            factor = 2 if crop else 1
            source = path
            with Image.open(path) as frame:
                full = state()["outputs"][0]["rect"]
                scale = (full["width"] / frame.width, full["height"] / frame.height)
                if crop:
                    source = path.with_name(path.stem + "-crop.png")
                    part = frame.convert("RGB").crop(crop)
                    part.resize((part.width * factor, part.height * factor), Image.Resampling.LANCZOS).save(source)
            tsv = subprocess.check_output(["tesseract", source, "stdout", "--psm", psm, "tsv"], text=True,
                                          env=dict(env, OMP_THREAD_LIMIT="1"), stderr=subprocess.DEVNULL, timeout=10)
            origin = crop[:2] if crop else (0, 0)
            return [((row.get("text") or "").strip(),
                     tuple(round((origin[axis] + (int(row[offset]) + int(row[size]) / 2) / factor) * scale[axis])
                           for axis, (offset, size) in enumerate((("left", "width"), ("top", "height")))))
                    for row in csv.DictReader(io.StringIO(tsv), delimiter="\t", quoting=csv.QUOTE_NONE)
                    if (row.get("text") or "").strip()]

        def word(label, expected):
            """Centre of the painted word expected, in layout coordinates, or None."""
            path = screen(label)
            hit = next((point for text, point in ocr(path) if ocr_text.matches(text, expected)), None)
            toplevel = terminal()
            if hit is None and toplevel:
                # The keyboard grid and the navigation bar below the terminal disturb sparse
                # segmentation of the whole frame; read the terminal toplevel on its own as well.
                with Image.open(path) as frame:
                    full = state()["outputs"][0]["rect"]
                    sx, sy = frame.width / full["width"], frame.height / full["height"]
                rect = toplevel["rect"]
                crop = (round(rect["x"] * sx), round(rect["y"] * sy),
                        round((rect["x"] + rect["width"]) * sx), round((rect["y"] + rect["height"]) * sy))
                hit = next((point for text, point in ocr(path, crop) if ocr_text.matches(text, expected)), None)
            return hit

        accessible = None

        def accessibility():
            nonlocal accessible
            if accessible is None:
                accessible = TerminalAccessibility(renderer, window["pid"], session)
                stack.callback(accessible.close)
            return accessible

        def painted_button(label, name, text):
            """Click target of a terminal button whose label is painted inside it.

            AT-SPI gives the button's place; OCR of exactly that rectangle in the
            composited frame proves its label is visible there, in this orientation."""
            def ready():
                x, y, width, height = accessibility().button(name)
                bounds = terminal()["rect"]
                left, top = bounds["x"] + x, bounds["y"] + y
                path = screen(label)
                with Image.open(path) as frame:
                    full = state()["outputs"][0]["rect"]
                    sx, sy = frame.width / full["width"], frame.height / full["height"]
                crop = (round(left * sx), round(top * sy), round((left + width) * sx), round((top + height) * sy))
                read = " ".join(text for text, _ in ocr(path, crop, "7"))
                (result / (label + ".button.txt")).write_text(f"{name}: {(left, top, width, height)}: {read}\n")
                return (left + width // 2, top + height // 2) if ocr_text.contains(read, text) else None

            return wait_for(ready, f"painted {text!r} on the accessible {name!r} button", session)

        def click(point):
            bounds = state()["outputs"][0]["rect"]
            pointer.send(f"move {point[0]} {point[1]} {bounds['width']} {bounds['height']}")
            pointer.send("press")
            pointer.send("release")

        def press(code, mods=0):
            for message in (f"m {mods} 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(message + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"

        modes = stage / "lib/mainline-shell/mainline-shell-output-modes"
        head = state()["outputs"][0]
        run(modes, "--transform", head["name"], "90")
        wait_for(lambda: state()["outputs"][0]["transform"] == "90", "portrait output", session)
        pointer = VirtualPointer(work, env)
        stack.callback(pointer.close)
        def home_terminal():
            # Home's full-width tiles reach below a 640 lp portrait: the wheel brings the second row up.
            hit = word("01-home", "Terminal")
            if hit is None:
                bounds = state()["outputs"][0]["rect"]
                pointer.send(f"move {bounds['width'] // 2} {bounds['height'] // 2} {bounds['width']} {bounds['height']}")
                pointer.send("scroll 30")
            return hit

        click(wait_for(home_terminal, "Home Terminal tile", session))
        window = wait_for(terminal, "mapped Mobile Terminal from Home", session)
        assert window["focused"] and window["maximized"], window
        assert wait_for(lambda: word("02-terminal", "Keyboard"), "Mobile Terminal controls", session)

        keyboard = stack.enter_context(subprocess.Popen([build_input(work)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"
        child = work / "pty-fixture.py"
        child.write_text(TUI)
        trace = work / "pty.json"
        owner = stack.enter_context(subprocess.Popen(["wl-copy", "--foreground", "--type", "text/plain;charset=utf-8"],
                                                     env=env, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                                                     stderr=subprocess.DEVNULL))
        stack.callback(owner.terminate)
        owner.stdin.write(f"python3 -B {child} {trace}".encode())
        owner.stdin.close()
        wait_for(lambda: subprocess.run(["wl-paste", "--no-newline"], env=env, capture_output=True,
                                        text=True, timeout=4).stdout.startswith("python3 -B"), "Wayland offer", session)
        press(47, 5)  # Ctrl+Shift+V to paste into VTE.
        time.sleep(.28)
        press(28)

        def pty():
            return json.loads(trace.read_text()) if trace.exists() else None

        start = wait_for(pty, "foreground PTY probe", session)
        assert start["uid"] == os.getuid() and start["tty"].startswith("/dev/pts/"), start
        closed_height = terminal()["rect"]["height"]
        portrait_output = state()["outputs"][0]["rect"]["height"]
        assert closed_height <= portrait_output - 48, terminal()
        screen("03-pty-before-ime")
        click(painted_button("04-keyboard-action", "Keyboard", "Keyboard"))
        try:
            wait_for(lambda: terminal()["rect"]["height"] < closed_height - 48, "committed portrait OSK area", session)
            portrait = wait_for(lambda: pty() if pty()["sizes"][-1]["rows"] < start["sizes"][-1]["rows"] else None,
                                "SIGWINCH on opening the OSK", session)
        except RuntimeError as error:
            screen("failed-portrait-ime")
            raise RuntimeError(f"{error}; window={terminal()}, PTY={pty()}") from error
        assert portrait["sizes"][-1]["columns"] == start["sizes"][-1]["columns"], portrait
        open_height = terminal()["rect"]["height"]
        open_reservation = portrait_output - open_height
        assert open_height < closed_height - 48, terminal()
        screen("05-portrait-ime")
        run(modes, "--transform", head["name"], "0")
        landscape_output = wait_for(lambda: state()["outputs"][0]["rect"] if state()["outputs"][0]["transform"] == "normal" else None,
                                    "landscape output", session)
        # The bar keeps its strip; the keyboard's five rows shrink to keep under half of the turned output, so
        # the terminal keeps rows of its own (the old keyboard kept its portrait height and left none).
        strip = portrait_output - closed_height
        assert open_reservation - strip >= 200, ("five full rows of keys in portrait", open_reservation, strip)
        try:
            wait_for(lambda: terminal()["rect"]["width"] == landscape_output["width"]
                     and 48 <= terminal()["rect"]["height"] <= landscape_output["height"] - strip - 100
                     and landscape_output["height"] - strip - terminal()["rect"]["height"] <= landscape_output["height"] // 2 + 12,
                     "committed visible landscape area above the keys and the bar", session)
        except RuntimeError as error:
            screen("failed-landscape")
            raise RuntimeError(f"{error}; window={terminal()}, PTY={pty()}") from error
        landscape = wait_for(lambda: pty() if pty()["sizes"][-1]["columns"] > portrait["sizes"][-1]["columns"] else None,
                             "SIGWINCH on rotation with the OSK visible", session)
        assert landscape["sizes"][-1]["rows"] >= 2, landscape
        assert terminal()["id"] == window["id"] and terminal()["pid"] == window["pid"]
        screen("06-landscape-ime")
        click(painted_button("07-keyboard-action", "Keyboard", "Keyboard"))
        expected = landscape_output["height"] - (portrait_output - closed_height)
        wait_for(lambda: abs(terminal()["rect"]["height"] - expected) <= 1,
                 f"committed restored area of {expected} lp", session)
        restored = wait_for(lambda: pty() if pty()["sizes"][-1]["rows"] > landscape["sizes"][-1]["rows"] else None,
                            "SIGWINCH on hiding the OSK", session)
        assert restored["sizes"][-1]["columns"] == landscape["sizes"][-1]["columns"], restored
        run(modes, "--transform", head["name"], "90")
        wait_for(lambda: terminal()["rect"]["width"] == head["rect"]["height"] and terminal()["rect"]["height"] == closed_height,
                 "committed portrait terminal area", session)
        returned = wait_for(lambda: pty() if pty()["sizes"][-1]["columns"] == start["sizes"][-1]["columns"] else None,
                            "SIGWINCH on return to portrait", session)
        assert returned["pid"] == start["pid"] and returned["sizes"][-1]["rows"] == start["sizes"][-1]["rows"]
        screen("08-portrait-restored")
        x, y, width, height = accessibility().button("Up", 48)
        bounds = terminal()["rect"]
        assert x >= 0 and y >= 0 and x + width <= bounds["width"] and y + height <= bounds["height"], (
            "Up touch target outside the committed terminal", (x, y, width, height), bounds)
        click((bounds["x"] + x + width // 2, bounds["y"] + y + height // 2))
        try:
            arrow = wait_for(lambda: pty() if "1b4f41" in pty()["received"] else None,
                             "Up in application cursor mode (SS3 A)", session)
        except RuntimeError as error:
            screen("failed-application-up")
            raise RuntimeError(f"{error}; Up={(x, y, width, height)}, window={terminal()}, "
                               f"PTY={pty()}") from error

        press(68, 1)  # Shift+F10 opens the native terminal menu.
        wait_for(lambda: word("09-context-menu", "Preferences"), "visible terminal context menu", session)
        # The keyboard menu initially selects Copy. Select all is the third
        # row. Keep the Wayland popup's keyboard grab for the whole action.
        press(108)
        press(108)
        press(28)
        screen("09-selection-after-menu")

        def clipboard(*options):
            try:
                result = subprocess.run(["wl-paste", *options], env=env, capture_output=True, text=True, timeout=2)
            except subprocess.TimeoutExpired:
                return None
            return result.stdout if MARKER in result.stdout else None

        # A Wayland roundtrip from the test pointer does not mean GTK has
        # released the popup grab or published the VTE selection yet.
        wait_for(lambda: clipboard("--primary"), "selected Unicode output", session)
        press(46, 5)  # Ctrl+Shift+C copies without interrupting the PTY child.
        try:
            copied = wait_for(clipboard, "copied Unicode", session)
        except RuntimeError:
            screen("09-copy-failed")
            raise
        assert copied and pty()["pid"] == start["pid"]
        screen("09-unicode-selection")
        os.kill(renderer, signal.SIGUSR2)
        wait_for(lambda: word("10-home-resume", "Favorites"), "Home visibly opened", session)
        favorites_label = word("10-home-resume", "Favorites")

        def resume_row():
            # Continue follows Favorites (the owner's reference) and may lie below a 640 lp fold: scroll to it,
            # then the Terminal row is the "Terminal" painted below the "Continue" heading.
            hits = list(ocr(screen("10-home-resume")))
            heading = next((point for text, point in hits if ocr_text.matches(text, "Continue")), None)
            rows = [point for text, point in hits if ocr_text.matches(text, "Terminal")]
            row = next((point for point in rows if heading and point[1] > heading[1]), None)
            if heading is None or row is None:
                bounds = state()["outputs"][0]["rect"]
                pointer.send(f"move {bounds['width'] // 2} {bounds['height'] // 2} {bounds['width']} {bounds['height']}")
                pointer.send("scroll 30")
                return None
            return heading, row

        continue_label, terminal_label = wait_for(resume_row, "Home Continue gives the terminal a labeled resume row",
                                                  session)
        assert favorites_label, "Home visibly opened with Favorites"
        click(terminal_label)
        wait_for(lambda: word("11-resumed-terminal", "Keyboard"), "original terminal visibly resumed", session)
        assert terminal()["id"] == window["id"] and terminal()["pid"] == window["pid"]
        screen("11-resumed-terminal")
        click(painted_button("12-exit-action", "Exit terminal", "Exit"))
        wait_for(lambda: terminal() is None, "mobile terminal closed", session)
        return {"window": window, "before": start, "portrait_ime": portrait, "landscape_ime": landscape,
                "landscape_after_hide": restored, "returned": returned, "unicode_clipboard": MARKER,
                "application_up_bytes": arrow["received"], "up_button_lp": [x, y, width, height],
                "labeled_continue_row": True, "same_window_and_pty": True, "closed": True}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--desktop-control", type=Path, required=True)
    parser.add_argument("--results", type=Path, required=True)
    args = parser.parse_args()
    args.results.mkdir(parents=True, exist_ok=True)
    receipt = exercise(args.stage.resolve(), args.desktop_control.resolve(), args.results.resolve())
    (args.results / "receipt.json").write_text(json.dumps(receipt, ensure_ascii=False, indent=2) + "\n")
    print("PASS native mobile Terminal, current-user PTY, SIGWINCH, selection and Unicode clipboard")
