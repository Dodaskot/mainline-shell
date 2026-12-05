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


    @unittest.skipUnless(Path("/usr/bin/vercmp").is_file(), "Arch version comparison required")
    def test_newer_system_package_wins_over_stale_profile(self):
        with tempfile.TemporaryDirectory() as home:
            root = Path(home)
            store = root / ".local/share/mainline-shell-installs"
            old = store / "0.1.8-70-x86_64"
            old_lib = old / "usr/lib/mainline-shell"
            old_lib.mkdir(parents=True)
            (old_lib / "mainline-compositor").touch(mode=0o755)
            old_launcher = old / "usr/bin/mainline-shell-session"
            old_launcher.parent.mkdir(parents=True)
            old_launcher.write_text("#!/bin/sh\necho OLD\n")
            old_launcher.chmod(0o755)
            (store / "current").symlink_to(old.name)
            system = root / "system/usr"
            launcher = system / "bin/mainline-shell-session"
            launcher.parent.mkdir(parents=True)
            launcher.write_bytes(LAUNCHER.read_bytes())
            launcher.chmod(0o755)
            marker = system / "share/mainline-shell/package-version"
            marker.parent.mkdir(parents=True)
            marker.write_text("0.1.8-71\n")
            lib = system / "lib/mainline-shell"
            lib.mkdir(parents=True)
            compositor = lib / "mainline-compositor"
            compositor.write_text("#!/bin/sh\nprintf '%s\\n' \"$MAINLINE_SHELL_LIBDIR\"\n")
            compositor.chmod(0o755)
            env = dict(HOME=home, PATH=os.defpath, XDG_RUNTIME_DIR=home)
            output = subprocess.check_output([launcher, "--direct", "--headless-test"], env=env, text=True)
            self.assertEqual(output.strip(), str(lib))
            self.assertEqual((store / "current").readlink(), Path(old.name))


if __name__ == "__main__":
    unittest.main()
