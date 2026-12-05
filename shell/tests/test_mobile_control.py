#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import os
import signal
import sys
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "session"))
from mobile_control import MobileControl
from mobile_inhibit import main


class MobileControlTest(unittest.TestCase):
    def setUp(self):
        self.control = MobileControl.__new__(MobileControl)
        self.control.external_app = False
        self.control.keyboard = Mock(shown=False)
        self.control.supervisor_fd = 10

    def test_external_app_gates_keyboard(self):
        c = self.control
        c.dispatch(b"keyboard-toggle")
        c.keyboard.set_visible.assert_not_called()
        c.dispatch(b"external-app-available")
        c.dispatch(b"keyboard-toggle")
        c.keyboard.set_visible.assert_called_once_with(True)
        c.keyboard.shown = True
        c.dispatch(b"keyboard-toggle")
        c.keyboard.set_visible.assert_called_with(False)
        c.dispatch(b"external-app-unavailable")
        self.assertFalse(c.external_app)
        c.keyboard.set_visible.assert_called_with(False)

    def test_hide_preferences_and_unknown_command(self):
        c = self.control
        c.dispatch(b"keyboard-hide")
        c.keyboard.set_visible.assert_called_once_with(False)
        c.dispatch(b"preferences-changed")
        c.keyboard.preferences_changed.assert_called_once()
        c.dispatch(b"not-a-command")
        self.assertEqual(len(c.keyboard.mock_calls), 2)

    @patch("mobile_control.signal.pidfd_send_signal")
    def test_logout_uses_exact_supervisor(self, send):
        self.control.dispatch(b"logout")
        send.assert_called_once_with(10, signal.SIGTERM)


class InhibitTest(unittest.TestCase):
    def test_fd_lifetime(self):
        read, write = os.pipe()
        try:
            def start(*args, **kwargs):
                os.fstat(write)
                self.assertEqual(kwargs["env"]["MAINLINE_SHELL_MOBILE_POWER_BUTTON_LOCK"], "1")
                child = Mock()
                def wait():
                    os.fstat(write)
                    return 17
                child.wait.side_effect = wait
                return child
            with patch("mobile_inhibit.acquire", return_value=write), patch("mobile_inhibit.subprocess.Popen", side_effect=start):
                self.assertEqual(main(["fixture"]), 17)
            with self.assertRaises(OSError):
                os.fstat(write)
        finally:
            os.close(read)

    def test_denial_never_launches(self):
        with patch("mobile_inhibit.acquire", side_effect=OSError("denied")), patch("mobile_inhibit.subprocess.Popen") as start:
            self.assertEqual(main(["fixture"]), 1)
            start.assert_not_called()


if __name__ == "__main__":
    unittest.main()
