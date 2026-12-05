#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise native Wayland touch routing including the external-app panel edge."""
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]

if __name__ == "__main__":
    subprocess.run(["make", "-C", str(ROOT / "ui"), "wayland-surfaces-test"], check=True)
