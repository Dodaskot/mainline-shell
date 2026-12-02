# SPDX-License-Identifier: MIT
"""Routes scoped actions to the direct mobile session's navigation process."""
import os
from pathlib import Path
import socket


def direct_mobile():
    return (os.environ.get("MAINLINE_SHELL_DIRECT") == "1"
            and os.environ.get("MAINLINE_SHELL_SESSION_PROFILE") == "mobile")


def control_endpoint():
    endpoint = os.environ.get("MAINLINE_SHELL_MOBILE_CONTROL")
    if direct_mobile() and endpoint:
        return Path(endpoint)
    return None


def send_action(action):
    endpoint = control_endpoint()
    if endpoint is None:
        raise ValueError("This Wayland display has no direct mobile session")
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as control:
        control.settimeout(1)
        # PRoot translates the Unix socket path during connect.
        control.connect(str(endpoint))
        control.send(action)
