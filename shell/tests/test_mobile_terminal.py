#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive the mobile Terminal page through Home, the Recovery keyboard, PTY resizes and the renderer's clipboard."""
import argparse
from contextlib import ExitStack
import csv
import io
import json
import os
from pathlib import Path
import re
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


def exercise(stage, control, result, scale_transition=False, cpu=False):
    with tempfile.TemporaryDirectory(prefix="ml-mob-term.") as name, ExitStack() as stack:
        work = Path(name)
        env = os.environ.copy()
        for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK", "DBUS_SESSION_BUS_ADDRESS"):
            env.pop(key, None)
        for key in ("HOME", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"):
            directory = work / ("run" if key == "XDG_RUNTIME_DIR" else key.lower())
            directory.mkdir(mode=0o700)
            env[key] = str(directory)
        env.update(MAINLINE_SHELL_LIBDIR=str(stage / "lib/mainline-shell"), MAINLINE_SHELL_MOBILE_SCALE="2",
                   LANG="C.UTF-8", LC_ALL="C.UTF-8", GIO_USE_VFS="local", GDK_BACKEND="wayland",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={work}/absent-system", GTK_USE_PORTAL="0", SHELL="/bin/sh")
        if scale_transition:
            env.update(MAINLINE_SHELL_PROFILE="1", WAYLAND_DEBUG="client")
        if cpu:
            env["MAINLINE_SHELL_GPU"] = "0"
        settings = Path(env["XDG_CONFIG_HOME"]) / "mainline-shell"
        settings.mkdir(mode=0o700)
        (settings / "settings.json").write_text(json.dumps({"theme": "daylight", "effects": 2, "language": 0}))
        session = stack.enter_context(process([stage / "bin/mainline-shell-mobile", "--headless-test"], env,
                                              result / "session.log"))
        if scale_transition:
            env.pop("WAYLAND_DEBUG")
        runtime = Path(env["XDG_RUNTIME_DIR"])
        display = wait_for(lambda: next((path for path in runtime.glob("ml-mobile.*/wayland-*") if path.is_socket()), None),
                           "private mobile Wayland display", session)
        env.update(XDG_RUNTIME_DIR=str(display.parent), WAYLAND_DISPLAY=display.name)
        state_dir = display.parent / "mainline-shell"
        wait_for(lambda: next(state_dir.glob("mobile-*.sock"), None), "mobile control socket", session)
        renderer = wait_for(lambda: int((state_dir / "shell.pid").read_text()) if (state_dir / "shell.pid").exists() else None,
                            "mobile renderer", session)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=5)

        def state():
            return json.loads(run(control, "state"))

        def screen(label):
            path = result / (label + ".png")
            run("grim", path)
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
            return next((point for text, point in ocr(screen(label)) if ocr_text.matches(text, expected)), None)

        accessible = None

        def accessibility():
            nonlocal accessible
            if accessible is None:
                accessible = TerminalAccessibility(renderer, renderer, session)
                stack.callback(accessible.close)
            return accessible

        def button(name, minimum=1):
            x, y, width, height = accessibility().button(name, minimum)
            return x + width // 2, y + height // 2

        def click(point):
            bounds = state()["outputs"][0]["rect"]
            pointer.send(f"move {point[0]} {point[1]} {bounds['width']} {bounds['height']}")
            pointer.send("press")
            pointer.send("release")

        def type_text(text):
            rows = {"1234567890-=": 2, "qwertyuiop[]": 16, "asdfghjkl;'": 30, "zxcvbnm,./": 44}
            shifted = dict(zip('!@#$%^&*()_+{}:"<>?', '1234567890-=[];\',./'))
            codes = {char: start + index for chars, start in rows.items() for index, char in enumerate(chars)}
            codes.update({" ": 57, "\n": 28})
            for char in text:
                if char in shifted:
                    press(codes[shifted[char]], 1)
                elif char.isupper():
                    press(codes[char.lower()], 1)
                else:
                    press(codes[char])

        def press(code, mods=0):
            for message in (f"m {mods} 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(message + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"

        modes = stage / "lib/mainline-shell/mainline-shell-output-modes"
        head = state()["outputs"][0]
        if scale_transition:
            run("wlr-randr", "--output", head["name"], "--custom-mode", "800x1280@60Hz",
                "--scale", "2", "--transform", "normal")
            wait_for(lambda: state()["outputs"][0]["rect"]["width"] == 400
                     and state()["outputs"][0]["rect"]["height"] == 640, "400 × 640 portrait", session)
        else:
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
        assert wait_for(lambda: word("02-terminal", "Terminal"), "Terminal page title", session)
        button("Keyboard")
        assert not any(window["app"] in (TERMINAL_ID, "org.dodaskot.MainlineShell.Terminal") for window in state()["windows"]), \
            "the Terminal is the renderer's page, not a separate client"

        keyboard = stack.enter_context(subprocess.Popen([build_input(work)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"
        child = work / "pty-fixture.py"
        child.write_text(TUI)
        trace = work / "pty.json"
        # Typed on the hardware keyboard: a clipboard client (wl-copy) would be an application window of
        # its own and take the phone's screen from the page for a moment.
        type_text(f"python3 -B {child} {trace}\n")

        def pty():
            return json.loads(trace.read_text()) if trace.exists() else None

        start = wait_for(pty, "foreground PTY probe", session)
        assert start["uid"] == os.getuid() and start["tty"].startswith("/dev/pts/"), start
        assert start["term"] == "xterm-256color", start
        screen("03-pty-before-keyboard")
        click(button("Keyboard"))
        try:
            portrait = wait_for(lambda: pty() if pty()["sizes"][-1]["rows"] < start["sizes"][-1]["rows"] else None,
                                "SIGWINCH on opening the page keyboard", session)
        except RuntimeError as error:
            screen("failed-portrait-keyboard")
            raise RuntimeError(f"{error}; PTY={pty()}") from error
        assert portrait["sizes"][-1]["columns"] == start["sizes"][-1]["columns"], portrait
        assert portrait["sizes"][-1]["rows"] >= 4, ("rows above the keyboard", portrait)
        screen("05-portrait-keyboard")
        if scale_transition:
            log_path = result / "session.log"
            phases = []
            expected_input = b""
            for percentage in (125, 150, 100, 200):
                scale = percentage / 100
                size = (round(400 * scale), round(640 * scale))
                offset = log_path.stat().st_size
                run("wlr-randr", "--output", head["name"], "--scale", str(scale),
                    "--custom-mode", f"{size[0]}x{size[1]}@60Hz")

                def terminal_presented():
                    log = log_path.read_bytes()[offset:].decode(errors="replace")
                    canvas = log.partition(f"mobile canvas scale={round(120 * scale)} ")[2]
                    frames = re.findall(r"^shell-profile terminal frame=(\d+) ", canvas, re.M)
                    if not frames:
                        return None
                    presented = f"shell-profile presented frame={frames[-1]} "
                    if presented not in canvas:
                        return None
                    if not cpu and f"shell-profile glass frame={frames[-1]} " not in canvas:
                        return None
                    return int(frames[-1])

                frame_id = wait_for(terminal_presented, f"presented Terminal at {percentage}%", session)
                click(button("w"))
                expected_input += b"w"
                live = wait_for(lambda: (current := pty()) and current["received"] == expected_input.hex() and current,
                                "same PTY accepts input after changing DPI", session)
                label = f"density-{percentage}"
                marker = wait_for(lambda: word(label, "PTY"), "painted PTY text at the new DPI", session)
                with Image.open(result / f"{label}.png") as image:
                    assert image.size == size
                phases.append({"percentage": percentage, "size_px": size, "frame": frame_id, "pty": live})
                (result / "density-receipt.json").write_text(json.dumps(phases, indent=2) + "\n")
                assert live["pid"] == portrait["pid"]
                assert live["sizes"] == portrait["sizes"], live["sizes"]
                if percentage == 125:
                    click(marker)
                    click(marker)
                    copy_started = log_path.stat().st_size
                    press(46, 5)  # Ctrl+Shift+C
                    wait_for(lambda: re.search(r'wl_data_device[#@]\d+\.selection\(wl_data_offer',
                                               log_path.read_bytes()[copy_started:].decode(errors="replace")),
                             "Wayland delivered the selected word's clipboard offer", session)
                    press(47, 5)  # Ctrl+Shift+V
                    expected_input += b"PTY"
                    try:
                        wait_for(lambda: pty()["received"] == expected_input.hex(),
                                 "word selected in the fractional pixel grid and pasted", session)
                    except RuntimeError as error:
                        screen("fractional-copy-failed")
                        raise RuntimeError(f"{error}; click={marker}; PTY={pty()}") from error
                    click((marker[0] + 50, marker[1] + 40))  # Clear the highlight before the next OCR capture.

            click(button("Keyboard"))
            restored = wait_for(lambda: (current := pty())
                                and len(current["sizes"]) == len(portrait["sizes"]) + 1 and current,
                                "SIGWINCH on hiding the keyboard after scale changes", session)
            assert restored["sizes"][-1] == dict(start["sizes"][-1], signal="SIGWINCH")
            return {"scale_transition": phases, "before_keyboard": start, "keyboard_open": portrait,
                    "keyboard_closed": restored, "cpu_requested": cpu}
        # The Recovery keyboard on the page types into the PTY: its own key w.
        click(button("w"))
        wait_for(lambda: "77" in pty()["received"], "a page key typed into the PTY", session)
        run(modes, "--transform", head["name"], "0")
        wait_for(lambda: state()["outputs"][0]["transform"] == "normal", "landscape output", session)
        landscape = wait_for(lambda: pty() if pty()["sizes"][-1]["columns"] != portrait["sizes"][-1]["columns"] else None,
                             "SIGWINCH on rotation with the keyboard shown", session)
        assert landscape["sizes"][-1]["rows"] >= 2, landscape
        screen("06-landscape-keyboard")
        click(button("Keyboard"))
        restored = wait_for(lambda: pty() if pty()["sizes"][-1]["rows"] > landscape["sizes"][-1]["rows"]
                            or pty()["sizes"][-1]["columns"] > landscape["sizes"][-1]["columns"] else None,
                            "SIGWINCH on hiding the keyboard", session)
        run(modes, "--transform", head["name"], "90")
        returned = wait_for(lambda: pty() if (pty()["sizes"][-1]["columns"], pty()["sizes"][-1]["rows"]) ==
                            (start["sizes"][-1]["columns"], start["sizes"][-1]["rows"]) else None,
                            "SIGWINCH on return to portrait", session)
        assert returned["pid"] == start["pid"]
        screen("08-portrait-restored")
        click(button("Up", 32))
        try:
            arrow = wait_for(lambda: pty() if "1b4f41" in pty()["received"] else None,
                             "Up in application cursor mode (SS3 A)", session)
        except RuntimeError as error:
            screen("failed-application-up")
            raise RuntimeError(f"{error}; PTY={pty()}") from error

        click(button("Terminal controls"))
        wait_for(lambda: word("09-context-menu", "Select"), "visible terminal menu", session)
        click(button("Select all"))
        screen("09-selection-after-menu")
        press(46, 5)  # Ctrl+Shift+C copies without interrupting the PTY child.
        time.sleep(.2)
        assert not pty()["received"].endswith("03"), "copy sent Ctrl+C"
        press(47, 5)  # Ctrl+Shift+V: the renderer's own clipboard gives the copied Unicode back to the PTY.
        try:
            wait_for(lambda: MARKER.encode().hex() in pty()["received"], "copied Unicode pasted back", session)
        except RuntimeError:
            screen("09-copy-failed")
            raise
        assert pty()["pid"] == start["pid"]
        screen("09-unicode-selection")
        os.kill(renderer, signal.SIGUSR2)
        wait_for(lambda: word("10-home-resume", "Favorites"), "Home visibly opened", session)

        def resume_row():
            # Continue follows Favorites and may lie below a 640 lp fold: scroll to it, then the
            # Terminal row is the "Terminal" painted below the "Continue" heading.
            hits = list(ocr(screen("10-home-resume")))
            heading = next((point for text, point in hits if ocr_text.matches(text, "Continue")), None)
            rows = [point for text, point in hits if ocr_text.matches(text, "Terminal")]
            row = next((point for point in rows if heading and point[1] > heading[1]), None)
            if heading is None or row is None:
                bounds = state()["outputs"][0]["rect"]
                pointer.send(f"move {bounds['width'] // 2} {bounds['height'] // 2} {bounds['width']} {bounds['height']}")
                pointer.send("scroll 30")
                return None
            return row

        click(wait_for(resume_row, "Home Continue gives the terminal a resume row", session))
        button("Keyboard")
        wait_for(lambda: word("11-resumed-terminal", "Terminal"), "the same terminal visibly resumed", session)
        assert pty()["pid"] == start["pid"], "the shell kept running behind Home"
        click(button("Terminal controls"))
        click(button("Exit terminal"))

        def probe_gone():
            try:
                os.kill(start["pid"], 0)
            except ProcessLookupError:
                return True
            return False

        wait_for(probe_gone, "Exit terminal ends the shell and its program", session)
        screen("12-closed")
        return {"before": start, "portrait_keyboard": portrait, "landscape_keyboard": landscape,
                "landscape_after_hide": restored, "returned": returned, "unicode_clipboard": MARKER,
                "application_up_bytes": arrow["received"], "resumed_same_pty": True, "closed": True}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--desktop-control", type=Path, required=True)
    parser.add_argument("--results", type=Path, required=True)
    parser.add_argument("--scale-transition", action="store_true", help="keep the PTY grid through live DPI changes")
    parser.add_argument("--cpu", action="store_true", help="use CPU glass for the Terminal page")
    args = parser.parse_args()
    args.results.mkdir(parents=True, exist_ok=True)
    receipt = exercise(args.stage.resolve(), args.desktop_control.resolve(), args.results.resolve(),
                       args.scale_transition, args.cpu)
    (args.results / "receipt.json").write_text(json.dumps(receipt, ensure_ascii=False, indent=2) + "\n")
    print("PASS mobile Terminal DPI and PTY grid" if args.scale_transition else
          "PASS mobile Terminal page, current-user PTY, SIGWINCH, selection and Unicode clipboard")
