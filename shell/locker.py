# SPDX-License-Identifier: MIT
"""Request the native Wayland session lock, waiting for compositor acknowledgement."""
import os
from pathlib import Path
import select
import subprocess

from common import require


def android_owns_lock():
    return (os.environ.get("MAINLINE_SHELL_NESTED") == "1"
            and os.environ.get("MAINLINE_SHELL_ANDROID_PREVIEW") == "1")


def executable():
    directory = Path(os.environ.get("MAINLINE_SHELL_LIBDIR", Path(__file__).parent))
    path = directory / "mainline-shell"
    if not os.access(path, os.X_OK):
        path = Path(__file__).resolve().parents[1] / "ui/mainline-shell"
    return path


def native_locker_available():
    return not android_owns_lock() and os.access(executable(), os.X_OK)


def lock():
    require(not android_owns_lock(), "ANDROID_SCREEN_LOCK",
            "Use the Android power button to lock this phone")
    require(native_locker_available(), "LOCKER_UNAVAILABLE", "Mainline session locker is unavailable")
    read, write = os.pipe()
    try:
        try:
            child = subprocess.Popen([str(executable()), "--wayland", "--lock"],
                env=dict(os.environ, MAINLINE_LOCK_READY_FD=str(write)),
                pass_fds=(write,), stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL, start_new_session=True)
        finally:
            os.close(write)
        # A timeout may already have acquired the session. Never send an
        # unlock signal, or terminate an acknowledged locker, as a fallback.
        ready = bool(select.select([read], [], [], 10)[0]) and os.read(read, 1) == b"L"
        if not ready:
            child.poll()
        require(ready, "LOCK_FAILED", "The compositor did not acknowledge session locking")
    finally:
        os.close(read)
    return {"ok": True, "mode": "desktop", "operation": "lock", "backend": "mainline"}
