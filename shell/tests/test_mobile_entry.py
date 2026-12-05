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
        self.command(self.lib / "auth_policy.py", """#!/usr/bin/env python3
import os, sys
from pathlib import Path
(Path(os.environ["TEST_STATE"]) / "auth-policy").touch()
sys.exit(1 if os.environ.get("TEST_NO_PAM") == "yes" else 0)
""")
        self.command(self.lib / "mobile_inhibit.py", """#!/usr/bin/env python3
import os, sys
from pathlib import Path
(Path(os.environ["TEST_STATE"]) / "inhibitor").write_text("\\n".join(sys.argv[1:]))
if os.environ.get("TEST_DENY") == "yes":
    sys.exit(13)
os.environ["MAINLINE_SHELL_MOBILE_POWER_BUTTON_LOCK"] = "1"
os.execvpe(sys.argv[1], sys.argv[1:], os.environ)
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

    def run_termux_guest(self, xdpyinfo):
        self.command(self.bin / "xdpyinfo", xdpyinfo)
        self.command(self.bin / "id", "#!/bin/sh\n[ \"$1\" = -u ] && echo 10516\n")
        self.command(self.bin / "weston", """#!/usr/bin/env python3
import os, signal, socket
server = socket.socket(socket.AF_UNIX)
server.bind(os.path.join(os.environ["XDG_RUNTIME_DIR"], "mainline-android-parent"))
signal.pause()
""")
        self.command(self.bin / "mainline-shell-mobile",
                     '#!/bin/sh\nprintf "%s %s\\n" "$MAINLINE_SHELL_MOBILE_PARENT_SIZE" "$MAINLINE_SHELL_MOBILE_SCALE"\n')
        preview = ENTRY.parents[1] / "preview/termux.sh"
        return subprocess.run(["sh", preview, "guest-start-direct", self.root],
                              env=dict(self.env, DISPLAY=":4"), capture_output=True, text=True, timeout=7)

    def test_termux_guest_consumes_full_display_report_while_waiting_for_portrait(self):
        result = self.run_termux_guest("""#!/usr/bin/env python3
import os, signal, stat
from pathlib import Path
state = Path(os.environ["TEST_STATE"])
first_probe = state / "query-started"
dimensions = "1272x2772" if first_probe.exists() else "1280x1024"
first_probe.touch()
if stat.S_ISFIFO(os.fstat(1).st_mode):
    # PRoot can retain a read handle after grep or awk exits.
    retained_reader = os.open("/proc/self/fd/1", os.O_RDONLY | os.O_NONBLOCK)
    signal.alarm(2)
os.write(1, f"  dimensions:    {dimensions} pixels\\n".encode() + b"display details\\n" * 100000)
with (state / "probes").open("a") as log:
    print(dimensions, file=log)
""")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.strip(), "1272x2772 2")
        self.assertEqual((self.root / "probes").read_text().splitlines(), ["1280x1024", "1272x2772"])

    def test_termux_guest_keeps_the_default_size_if_android_has_not_attached(self):
        self.command(self.bin / "sleep", '#!/bin/sh\n[ "$1" = .25 ] || exec /bin/sleep "$@"\n')
        result = self.run_termux_guest("""#!/bin/sh
echo query >> "$TEST_STATE/probes"
echo 'dimensions: 1280x1024 pixels'
""")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.strip(), "1280x1024 2")
        self.assertEqual(len((self.root / "probes").read_text().splitlines()), 25)

    def test_termux_guest_rejects_stalled_or_invalid_display_before_weston(self):
        for xdpyinfo, error in (("exec sleep 30", "Could not query Termux:X11"),
                                ("echo 'dimensions: unknown pixels'", "No dimensions reported")):
            with self.subTest(xdpyinfo=xdpyinfo):
                result = self.run_termux_guest("#!/bin/sh\n" + xdpyinfo + "\n")
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(error, result.stderr)
                self.assertFalse((self.root / ".cache/mainline-android-preview/runtime-direct").exists())

    def compositor(self):
        args, env = json.loads((self.root / "compositor").read_text())
        self.assertEqual(args[-2:], ["--", str(self.lib / "mobile-session-start")])
        self.assertEqual(env["MAINLINE_SHELL_SESSION_PROFILE"], "mobile")
        self.assertIsNone(env["MAINLINE_SHELL_DESKTOP"])
        self.assertIsNone(env["SWAYSOCK"])
        return args, env

    def test_native_transfers_logind_power_handling_before_start(self):
        self.assertEqual(self.invoke().returncode, 0)
        self.assertTrue((self.root / "auth-policy").exists())
        inhibitor = (self.root / "inhibitor").read_text().splitlines()
        self.assertEqual(inhibitor, [str(self.lib / "mainline-compositor"),
                                     "--", str(self.lib / "mobile-session-start")])
        args, env = self.compositor()
        self.assertEqual(args[0], "--")
        self.assertEqual(env["MAINLINE_SHELL_MOBILE_POWER_BUTTON_LOCK"], "1")
        self.assertEqual(env["MAINLINE_SHELL_NESTED"], "0")
        self.assertEqual(env["XDG_RUNTIME_DIR"], str(self.runtime))

    def test_missing_pam_policy_prevents_native_login(self):
        self.assertEqual(self.invoke(TEST_NO_PAM="yes").returncode, 1)
        self.assertTrue((self.root / "auth-policy").exists())
        self.assertFalse((self.root / "inhibitor").exists())
        self.assertFalse((self.root / "compositor").exists())

    def test_inhibitor_failure_leaves_compositor_unstarted(self):
        self.assertEqual(self.invoke(TEST_DENY="yes").returncode, 13)
        self.assertFalse((self.root / "compositor").exists())

    def test_rootless_nested_preserves_parent_and_has_no_inhibitor(self):
        result = self.invoke(WAYLAND_DISPLAY="android-parent", MAINLINE_SHELL_ANDROID_PREVIEW="1")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertFalse((self.root / "inhibitor").exists())
        self.assertFalse((self.root / "auth-policy").exists())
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
