#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run a headless test and its D-Bus-activated services in a disposable runtime."""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
import time


def isolated_environ():
    """os.environ without anything of the session the test was started from."""
    env = dict(os.environ)
    for key in ("DBUS_SESSION_BUS_ADDRESS", "AT_SPI_BUS_ADDRESS", "DISPLAY", "XAUTHORITY",
                "WAYLAND_DISPLAY", "WAYLAND_SOCKET", "SWAYSOCK", "I3SOCK", "NO_AT_BRIDGE",
                "XDG_SESSION_ID", "XDG_SEAT", "XDG_VTNR"):
        env.pop(key, None)
    # Nothing of a running Mainline, audio or wlroots session may leak in: a test chrome
    # inherited the real notification socket and showed the owner's own history, and the
    # Audio popup listed the owner's real outputs. Tests set what they need themselves.
    for key in list(env):
        # A caller's own test switches (MAINLINE_TEST_*, *_EVIDENCE output paths) still pass.
        if key.startswith(("MAINLINE_", "PULSE_", "PIPEWIRE_", "WLR_")) and \
                not key.startswith("MAINLINE_TEST_") and not key.endswith("_EVIDENCE"):
            del env[key]
    return env


def install_a11y_service(services):
    # Serve org.a11y.Bus with dbus-daemon independently of the caller's cgroup.
    services.mkdir(parents=True, exist_ok=True)
    launcher = shlex.join([sys.executable, "-I", "-B", str(Path(__file__).with_name("a11y_bus.py"))])
    (services / "org.a11y.Bus.service").write_text(
        f"[D-BUS Service]\nName=org.a11y.Bus\nExec={launcher}\n")


def private_bus(command, **overrides):
    # The bus daemon supplies the launch environment for org.a11y.Bus.
    # Setting XDG_RUNTIME_DIR only in the test child is too late.
    directory = tempfile.mkdtemp(prefix="mainline-bus-")
    try:
        base = Path(directory)
        env = isolated_environ()
        env.update(HOME=directory, XDG_RUNTIME_DIR=directory,
                   XDG_CONFIG_HOME=str(base / "config"), XDG_CACHE_HOME=str(base / "cache"),
                   XDG_DATA_HOME=str(base / "data"), XDG_STATE_HOME=str(base / "state"),
                   GIO_USE_VFS="local", GSETTINGS_BACKEND="memory", **overrides)
        # $XDG_RUNTIME_DIR/dbus-1/services precedes the system service files.
        install_a11y_service(base / "dbus-1/services")
        return subprocess.call(["dbus-run-session", "--", *command], env=env)
    finally:
        # The document portal may still be unmounting its FUSE filesystem as
        # dbus-run-session exits. Never recurse into an activated service's mount.
        for _ in range(50):
            cleanup = subprocess.run(["find", directory, "-xdev", "-depth", "-delete"], capture_output=True)
            if cleanup.returncode == 0 or not base.exists():
                break
            time.sleep(.1)
        else:
            raise RuntimeError(f"Could not remove test runtime {directory}: {cleanup.stderr.decode()}")


def start_private_test(**overrides):
    if sys.argv[1:2] != ["--private-bus"]:
        sys.exit(private_bus([sys.executable, "-B", sys.argv[0], "--private-bus", *sys.argv[1:]], **overrides))
    del sys.argv[1]
