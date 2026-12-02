#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify mobile launch routing without a real logind inhibitor or compositor."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ENTRY = Path(__file__).resolve().parents[1] / "session/mainline-shell-mobile"


class MobileEntryTest(unittest.TestCase):
    def setUp(self):
        area = tempfile.TemporaryDirectory()
        self.addCleanup(area.cleanup)
        self.root = Path(area.name)
        self.bin = self.root / "bin"
        self.lib = self.root / "lib"
        self.runtime = self.root / "runtime"
        for directory in (self.bin, self.lib, self.runtime):
            directory.mkdir(mode=0o700)
        self.command(self.bin / "systemd-inhibit", """#!/bin/sh
printf '%s\n' "$@" > "$TEST_STATE/inhibitor"
[ "${TEST_DENY:-}" != yes ] || exit 13
shift 4
exec "$@"
""")
        self.command(self.bin / "dbus-run-session", """#!/bin/sh
test "$1" = --
shift
export DBUS_SESSION_BUS_ADDRESS=private-test-bus
exec "$@"
""")
        self.command(self.lib / "mobile-session-start", "#!/bin/sh\nexit 0\n")
        self.command(self.lib / "mainline-compositor", """#!/usr/bin/env python3
import os, json, sys
from pathlib import Path
keys = ("MAINLINE_SHELL_SESSION_PROFILE", "MAINLINE_SHELL_MOBILE_POWER_BUTTON_LOCK",
        "MAINLINE_SHELL_NESTED", "MAINLINE_SHELL_DESKTOP", "SWAYSOCK", "WAYLAND_DISPLAY",
        "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS")
result = [sys.argv[1:], {name: os.environ.get(name) for name in keys}]
(Path(os.environ["TEST_STATE"]) / "compositor").write_text(json.dumps(result))
""")
        self.env = {
            "PATH": f"{self.bin}{os.pathsep}{os.environ['PATH']}",
            "HOME": str(self.root),
            "XDG_RUNTIME_DIR": str(self.runtime),
            "MAINLINE_SHELL_LIBDIR": str(self.lib),
            "DBUS_SESSION_BUS_ADDRESS": "outer-test-bus",
            "MAINLINE_SHELL_MOBILE_POWER_BUTTON_LOCK": "1",
            "MAINLINE_SHELL_DESKTOP": "1",
            "SWAYSOCK": "legacy-test-socket",
            "TEST_STATE": str(self.root),
        }

    def command(self, path, text):
        path.write_text(text)
        path.chmod(0o755)

    def invoke(self, *args, **env):
        return subprocess.run([ENTRY, *args], env=dict(self.env, **env),
                              check=False, capture_output=True, timeout=5)

    def compositor(self):
        args, env = json.loads((self.root / "compositor").read_text())
        self.assertEqual(args[-2:], ["--", str(self.lib / "mobile-session-start")])
        self.assertEqual(env["MAINLINE_SHELL_SESSION_PROFILE"], "mobile")
        self.assertIsNone(env["MAINLINE_SHELL_DESKTOP"])
        self.assertIsNone(env["SWAYSOCK"])
        return args, env

    def test_native_transfers_logind_power_handling_before_start(self):
        self.assertEqual(self.invoke().returncode, 0)
        inhibitor = (self.root / "inhibitor").read_text().splitlines()
        self.assertEqual(inhibitor[:3], [
            "--what=handle-power-key", "--mode=block", "--who=Mainline Shell",
        ])
        self.assertEqual(inhibitor[4:6], ["env", "MAINLINE_SHELL_MOBILE_POWER_BUTTON_LOCK=1"])
        args, env = self.compositor()
        self.assertEqual(args[0], "--")
        self.assertEqual(env["MAINLINE_SHELL_MOBILE_POWER_BUTTON_LOCK"], "1")
        self.assertEqual(env["MAINLINE_SHELL_NESTED"], "0")
        self.assertEqual(env["XDG_RUNTIME_DIR"], str(self.runtime))

    def test_inhibitor_failure_leaves_compositor_unstarted(self):
        self.assertEqual(self.invoke(TEST_DENY="yes").returncode, 13)
        self.assertFalse((self.root / "compositor").exists())

    def test_rootless_nested_preserves_parent_and_has_no_inhibitor(self):
        result = self.invoke(WAYLAND_DISPLAY="android-parent", MAINLINE_SHELL_ANDROID_PREVIEW="1")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertFalse((self.root / "inhibitor").exists())
        _, env = self.compositor()
        self.assertIsNone(env["MAINLINE_SHELL_MOBILE_POWER_BUTTON_LOCK"])
        self.assertEqual(env["MAINLINE_SHELL_NESTED"], "1")
        self.assertEqual(env["WAYLAND_DISPLAY"], str(self.runtime / "android-parent"))
        self.assertEqual(env["DBUS_SESSION_BUS_ADDRESS"], "private-test-bus")
        self.assertEqual(Path(env["XDG_RUNTIME_DIR"]).parent, self.runtime)
        self.assertFalse(Path(env["XDG_RUNTIME_DIR"]).exists())

    def test_headless_never_inherits_a_parent_or_inhibits_power(self):
        result = self.invoke("--headless-test", WAYLAND_DISPLAY="outer-test")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertFalse((self.root / "inhibitor").exists())
        args, env = self.compositor()
        self.assertEqual(args[0], "--headless-test")
        self.assertIsNone(env["MAINLINE_SHELL_MOBILE_POWER_BUTTON_LOCK"])
        self.assertIsNone(env["WAYLAND_DISPLAY"])


if __name__ == "__main__":
    unittest.main()
