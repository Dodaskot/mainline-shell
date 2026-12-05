#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build and run Mainline Desktop as an ordinary user in an isolated preview."""
import argparse
import os
from pathlib import Path
import signal
import subprocess
import tempfile
import time
from private_bus import isolated_environ


ROOT = Path(__file__).resolve().parents[2]


def parent_display():
    name = os.environ.get("WAYLAND_DISPLAY", "")
    if not name:
        raise SystemExit("Launch this preview from a Wayland session, or use --headless.")
    display = Path(name)
    if not display.is_absolute():
        display = Path(os.environ["XDG_RUNTIME_DIR"]) / display
    if not display.is_socket():
        raise SystemExit(f"The Wayland socket is unavailable: {display}")
    return str(display)


def smoke_test(runtime, server, control, env):
    deadline = time.monotonic() + 8
    while server.poll() is None and time.monotonic() < deadline:
        socket = next((path for path in runtime.glob("wayland-*") if path.is_socket()), None)
        if socket and any((runtime / "mainline-shell").glob("notifications-*.sock")):
            output = subprocess.check_output([control, "state"],
                                             env=dict(env, WAYLAND_DISPLAY=socket.name), timeout=3)
            print(output.decode().strip())
            return 0
        time.sleep(.05)
    raise SystemExit("The preview failed to open a Wayland display.")


def source_desktop_stage(base):
    dest = base / "stage"
    subprocess.run(["make", "-j4", "install-desktop", f"DESTDIR={dest}", "PREFIX=/usr"], cwd=ROOT, check=True)
    return dest / "usr"


def run(options):
    if not os.geteuid():
        raise SystemExit("Run the preview as a desktop user.")
    parent = None if options.headless else parent_display()
    with tempfile.TemporaryDirectory(prefix="mainline-preview-") as directory:
        base = Path(directory)
        stage = options.stage
        if stage is None:
            stage = source_desktop_stage(base)
        stage = stage.resolve()
        lib = stage / "lib/mainline-shell"
        runtime = base / "run"
        home = base / "home"
        for folder in (runtime, home):
            folder.mkdir(mode=0o700)
        env = dict(isolated_environ(), HOME=str(home), XDG_CONFIG_HOME=str(home / ".config"),
                   XDG_DATA_HOME=str(home / ".local/share"), XDG_CACHE_HOME=str(home / ".cache"),
                   XDG_STATE_HOME=str(home / ".local/state"), XDG_CONFIG_DIRS="/etc/xdg",
                   XDG_RUNTIME_DIR=str(runtime), XDG_DATA_DIRS=f"{stage}/share:/usr/share",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/private-system-bus",
                   MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_NESTED="1",
                   GIO_USE_VFS="local", GDK_BACKEND="wayland", PATH=f"{stage}/bin:{os.environ['PATH']}")
        for key in ("DISPLAY", "SWAYSOCK", "I3SOCK", "WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DBUS_SESSION_BUS_ADDRESS",
                    "AT_SPI_BUS_ADDRESS", "PIPEWIRE_RUNTIME_DIR", "PIPEWIRE_REMOTE", "PULSE_RUNTIME_PATH",
                    "PULSE_SERVER", "MAINLINE_SHELL_SESSION_PROFILE", "WLR_BACKENDS", "WLR_RENDERER"):
            env.pop(key, None)
        argv = ["dbus-run-session", "--", lib / "mainline-compositor"]
        if options.headless:
            argv.append("--headless-test")
        else:
            env["WAYLAND_DISPLAY"] = parent
        argv.extend(("--", lib / "native-session-start"))
        with subprocess.Popen(argv, env=env, start_new_session=True) as server:
            try:
                print(f"Preview Wayland runtime: {runtime}", flush=True)
                return smoke_test(runtime, server, lib / "mainline-desktop-control", env) if options.check else server.wait()
            except KeyboardInterrupt:
                return 130
            finally:
                if server.poll() is None:
                    os.killpg(server.pid, signal.SIGTERM)
                    try:
                        server.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        os.killpg(server.pid, signal.SIGKILL)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, help="Reuse a staged /usr directory from an existing build")
    parser.add_argument("--headless", action="store_true", help="Use a virtual output instead of opening a window")
    parser.add_argument("--check", action="store_true", help="Verify startup and exit")
    raise SystemExit(run(parser.parse_args()))
