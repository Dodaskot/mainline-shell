#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify that a local update selects one version for the lifetime of a login."""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest


LAUNCHER = Path(__file__).resolve().parents[1] / "session/mainline-shell-session"


class DesktopUpdateLogin(unittest.TestCase):
    def test_selected_package_stays_pinned(self):
        with tempfile.TemporaryDirectory() as home:
            store = Path(home) / ".local/share/mainline-shell-installs"
            version = store / "0.1.8-62-x86_64"
            lib = version / "usr/lib/mainline-shell"
            lib.mkdir(parents=True)
            (lib / "mainline-compositor").touch(mode=0o755)
            launcher = version / "usr/bin/mainline-shell-session"
            launcher.parent.mkdir(parents=True)
            launcher.write_text(
                '#!/bin/sh\n'
                'printf "%s\\n" "$0" "$1" "$2" "$MAINLINE_SHELL_LIBDIR" "$PATH" "$XDG_DATA_DIRS"\n'
            )
            launcher.chmod(0o755)
            (store / "current").symlink_to(version.name)
            env = dict(HOME=home, PATH=os.defpath, XDG_DATA_DIRS="/example/share")
            output = subprocess.check_output([LAUNCHER, "--direct", "--headless-test"], env=env, text=True)
            self.assertEqual(output.splitlines(), [
                str(launcher), "--direct", "--headless-test", str(lib),
                f"{version}/usr/bin:{os.defpath}", f"{version}/usr/share:/example/share",
            ])
            env["MAINLINE_SHELL_LIBDIR"] = str(Path(home) / "explicit-stage")
            attempt = subprocess.run([LAUNCHER, "--direct"], env=env, capture_output=True, text=True)
            self.assertNotEqual(attempt.returncode, 0)
            self.assertIn("Install the Mainline compositor", attempt.stderr)


if __name__ == "__main__":
    unittest.main()
