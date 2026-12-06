#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
from argparse import Namespace
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "session"))
import desktop_system_updates as updates


class SystemUpdatesTests(unittest.TestCase):
    def test_selects_manager_from_os_release(self):
        def path(name):
            return f"/usr/bin/{name}"

        for release, kind in (({"ID": "manjaro", "ID_LIKE": "arch"}, "pacman"),
                              ({"ID": "linuxmint", "ID_LIKE": "ubuntu debian"}, "APT"),
                              ({"ID": "rocky", "ID_LIKE": "rhel centos fedora"}, "DNF"),
                              ({"ID": "opensuse-tumbleweed", "ID_LIKE": "suse"}, "PackageKit")):
            with self.subTest(release=release), patch.object(updates.platform, "freedesktop_os_release", return_value=release), \
                    patch.object(updates, "executable", side_effect=path), patch.object(updates, "packagekit"):
                self.assertEqual(updates.backend().kind, kind)

    def test_counts_newest_packages_without_running_the_upgrade(self):
        snapshots = (
            (updates.Backend("pacman", "/usr/bin/pacman", "/usr/bin/checkupdates"),
             "bash 1 -> 2\npython 1 -> 2\npython 1 -> 2\n", 0, 2),
            (updates.Backend("pacman", "/usr/bin/pacman", "/usr/bin/checkupdates"), "", 2, 0),
            (updates.Backend("pacman", "/usr/bin/pacman"), "", 1, 0),
            (updates.Backend("pacman", "/usr/bin/pacman"), "firefox 146.0.1-1 -> 161.0.1-1 [ignored]\n", 0, 0),
            (updates.Backend("APT", "/usr/bin/apt-get"),
             "2 upgraded, 1 newly installed, 0 to remove and 5 not upgraded.\n", 0, 2),
            (updates.Backend("DNF", "/usr/bin/dnf5"), "python.x86_64\npython.i686\npython.x86_64\n", 0, 2),
        )
        for manager, listing, rc, count in snapshots:
            with self.subTest(manager=manager, rc=rc), patch.object(updates, "query", return_value=Namespace(
                    stdout=listing, stderr="", returncode=rc)) as query:
                self.assertEqual(updates.pending(manager), count)
                self.assertNotIn("-Syu", query.call_args[0][0])
                self.assertNotIn("upgrade", query.call_args[0][0])

    def test_failed_query_is_unknown(self):
        manager = updates.Backend("pacman", "/usr/bin/pacman", "/usr/bin/checkupdates")
        with patch.object(updates, "backend", return_value=manager), \
                patch.object(updates, "commands", return_value=[["sudo", "pacman", "-Syu"]]), \
                patch.object(updates, "pending", side_effect=subprocess.TimeoutExpired("checkupdates", 60)):
            result = updates.check()
        self.assertEqual(result["state"], "error")
        self.assertNotIn("count", result)
        self.assertTrue(result["can_install"])

    def test_uses_interactive_native_full_upgrade(self):
        steps = {
            "pacman": [["/usr/bin/sudo", "/usr/bin/pacman", "-Syu"]],
            "APT": [["/usr/bin/sudo", "/usr/bin/apt-get", "update"],
                    ["/usr/bin/sudo", "/usr/bin/apt-get", "dist-upgrade"]],
            "DNF": [["/usr/bin/sudo", "/usr/bin/dnf5", "--refresh", "upgrade"]],
            "PackageKit": [["/usr/bin/pkcon", "refresh"], ["/usr/bin/pkcon", "update"]],
        }
        for kind, expected in steps.items():
            with self.subTest(kind=kind), patch.object(updates.os, "geteuid", return_value=1000), \
                    patch.object(updates, "executable", return_value="/usr/bin/sudo"):
                manager = updates.Backend(kind, expected[0][0 if kind == "PackageKit" else 1])
                self.assertEqual(updates.commands(manager), expected)

    def test_never_runs_the_package_manager_without_a_terminal(self):
        with patch.object(updates.sys.stdin, "isatty", return_value=False), patch.object(updates, "backend") as backend:
            self.assertEqual(updates.run_in_terminal(), 2)
        backend.assert_not_called()

    def test_does_not_upgrade_if_refresh_fails(self):
        with patch.object(updates.sys.stdin, "isatty", return_value=True), \
                patch.object(updates.sys.stdout, "isatty", return_value=True), \
                patch.object(updates, "backend", return_value=updates.Backend("APT", "/usr/bin/apt-get")), \
                patch.object(updates, "commands", return_value=[["refresh"], ["upgrade"]]), \
                patch("builtins.input", return_value=""), patch("builtins.print"), \
                patch.object(updates.subprocess, "run", return_value=Namespace(returncode=1)) as run:
            self.assertEqual(updates.run_in_terminal(), 1)
        run.assert_called_once_with(["refresh"], check=False)

    def test_reads_zero_from_the_shared_cache_without_a_query(self):
        with tempfile.TemporaryDirectory() as work, patch.object(updates, "check", return_value={
                "state": "ready", "count": 0}) as query:
            directory = Path(work)
            first = updates.refresh(directory)
            self.assertEqual(first["count"], 0)
            self.assertEqual(updates.refresh(directory), first)
            self.assertEqual(json.loads((directory / "system-updates.json").read_text()), first)
            query.assert_called_once()

    def test_retries_an_old_error_and_rejects_an_invalid_ready_result(self):
        with tempfile.TemporaryDirectory() as work, patch.object(updates, "check", return_value={
                "state": "unsupported"}) as query:
            directory = Path(work)
            target = directory / "system-updates.json"
            target.write_text(json.dumps({"state": "error", "checked_at": 1}))
            self.assertEqual(updates.refresh(directory)["state"], "unsupported")
            target.write_text(json.dumps({"state": "ready", "checked_at": int(updates.time.time())}))
            self.assertEqual(updates.refresh(directory)["state"], "unsupported")
            self.assertEqual(query.call_count, 2)


if __name__ == "__main__":
    unittest.main()
