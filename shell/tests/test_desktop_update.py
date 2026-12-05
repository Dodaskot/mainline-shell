#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise verified user updates with signed, isolated Arch package fixtures."""

from concurrent.futures import ThreadPoolExecutor
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "session"))
import desktop_update as updater


RUNNING = "0.1.8-60"
FIRST = "0.1.8-61"
SECOND = "0.1.8-62"


@unittest.skipUnless(all(shutil.which(tool) for tool in ("gpg", "gpgv", "repo-add", "pacman", "vercmp", "zstd")),
                     "The signed local fixture requires Arch package tools")
class DesktopUpdate(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temporary = tempfile.TemporaryDirectory(prefix="mainline-updater-test-")
        cls.addClassCleanup(temporary.cleanup)
        cls.root = Path(temporary.name)
        cls.keyhome = cls.root / "gnupg"
        cls.keyhome.mkdir(mode=0o700)
        cls.command_env = dict(os.environ, GNUPGHOME=str(cls.keyhome), LC_ALL="C")
        cls.addClassCleanup(subprocess.run, ["gpgconf", "--kill", "all"], env=cls.command_env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        cls.run_command("gpg", "--batch", "--pinentry-mode", "loopback", "--passphrase", "",
                        "--quick-generate-key", "Mainline isolated fixture <update@example.invalid>", "ed25519", "sign", "0")
        cls.keyring = cls.root / "fixture.gpg"
        cls.keyring.write_bytes(cls.run_command("gpg", "--batch", "--export"))

    @classmethod
    def run_command(cls, *arguments):
        result = subprocess.run(arguments, env=cls.command_env, capture_output=True, timeout=30)
        if result.returncode:
            raise AssertionError(f"{arguments}: {result.stdout!r} {result.stderr!r}")
        return result.stdout

    def setUp(self):
        temporary = tempfile.TemporaryDirectory(dir=self.root)
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name)
        self.home = self.directory / "home"
        self.home.mkdir()
        self.channel = self.directory / "repo"
        self.channel.mkdir()
        self.config = self.home / ".config" / "mainline-shell" / "desktop-update.json"
        self.config.parent.mkdir(parents=True)
        self.config.write_text(json.dumps({"source": str(self.channel), "keyring": str(self.keyring)}), encoding="utf-8")
        live_env = {
            "HOME": str(self.home), "XDG_CONFIG_HOME": str(self.home / ".config"),
            "MAINLINE_SHELL_LIBDIR": str(self.directory / "unversioned" / "usr" / "lib" / "mainline-shell"),
            "MAINLINE_SHELL_PACKAGE_VERSION": RUNNING,
        }
        environment = patch.dict(os.environ, live_env)
        environment.start()
        self.addCleanup(environment.stop)
        self.installs = self.home / ".local" / "share" / "mainline-shell-installs"

    def signed_release(self, version=FIRST, entry=None, depend="zstd>=1", pam_policy=None):
        raw = self.directory / "package.tar"
        filename = f"mainline-shell-desktop-{version}-x86_64.pkg.tar.zst"
        path = self.channel / filename
        with tarfile.open(raw, "w") as archive:
            def file(name, body, mode=0o644):
                item = tarfile.TarInfo(name)
                item.size = len(body)
                item.mode = mode
                archive.addfile(item, io.BytesIO(body))

            info = f"""pkgname = mainline-shell-desktop
pkgbase = mainline-shell-desktop
pkgver = {version}
pkgdesc = Signed desktop updater fixture
builddate = 1700000000
size = 128
arch = x86_64
depend = {depend}
"""
            file(".PKGINFO", info.encode())
            file(".INSTALL", b"should never run or be extracted", mode=0o755)
            for executable in updater.REQUIRED_EXECUTABLES:
                file(executable, b"#!/bin/sh\nexit 0\n", mode=0o4755)
            file("usr/share/mainline-shell/package-version", f"{version}\n".encode())
            file("usr/share/mainline-shell/test-data", b"layout data\n")
            for name, kind, target in (
                ("data-link", tarfile.SYMTYPE, "../mainline-shell/test-data"),
                ("data-copy", tarfile.LNKTYPE, "usr/share/mainline-shell/test-data"),
            ):
                link = tarfile.TarInfo(f"usr/share/mainline-shell/{name}")
                link.type = kind
                link.linkname = target
                archive.addfile(link)
            if pam_policy is not None:
                for directory in ("etc", "etc/pam.d"):
                    item = tarfile.TarInfo(directory)
                    item.type = tarfile.DIRTYPE
                    archive.addfile(item)
                file(str(updater.PAM_MEMBER), pam_policy)
                file(str(updater.UNLOCK_MEMBER), b"#!/bin/sh\nexit 0\n", mode=0o755)
            if entry:
                archive.addfile(entry)
        self.run_command("zstd", "-qf", raw, "-o", path)
        self.run_command("gpg", "--batch", "--detach-sign", path)
        self.run_command("repo-add", "--sign", self.channel / "mainline-shell-desktop.db.tar.gz", path)
        return path

    def test_check_install_and_resolve_running_version(self):
        package = self.signed_release()
        expected = {"state": "available", "running": RUNNING, "installed": RUNNING,
                    "latest": FIRST, "source": str(self.channel)}
        self.assertEqual(updater.check(), expected)
        self.assertFalse(self.installs.exists())
        expected.update(state="pending", installed=FIRST)
        self.assertEqual(updater.install(expected_version=FIRST), expected)
        current = self.installs / "current"
        self.assertEqual(current.readlink(), Path(f"{FIRST}-x86_64"))
        self.assertEqual((current / "package-version").read_text().strip(), FIRST)
        self.assertEqual((current / "package.sha256").read_text().split(),
                         [hashlib.sha256(package.read_bytes()).hexdigest(), package.name])
        self.assertIn(f"pkgver = {FIRST}", (current / ".PKGINFO").read_text())
        self.assertFalse((current / ".INSTALL").exists())
        self.assertEqual((current / "usr/bin/mainline-shell").stat().st_mode & 0o7777, 0o755)
        data = current / "usr/share/mainline-shell"
        self.assertEqual((data / "data-link").read_text(), "layout data\n")
        self.assertEqual((data / "data-copy").stat().st_ino, (data / "test-data").stat().st_ino)
        with patch.dict(os.environ, MAINLINE_SHELL_LIBDIR=str((current / "usr/lib/mainline-shell").resolve())):
            expected.update(state="current", running=FIRST)
            self.assertEqual(updater.check(), expected)

    def test_fixed_legacy_and_stage_versions(self):
        self.signed_release()
        legacy = self.installs / f"{FIRST}-x86_64" / "usr/lib/mainline-shell"
        legacy.mkdir(parents=True)
        with patch.dict(os.environ, MAINLINE_SHELL_LIBDIR=str(legacy)):
            self.assertEqual(updater.check()["running"], FIRST)
            self.assertEqual(updater.check()["state"], "current")
        staged = self.directory / "stage/usr"
        marker = staged / "share/mainline-shell/package-version"
        marker.parent.mkdir(parents=True)
        marker.write_text(SECOND + "\n", encoding="utf-8")
        with patch.dict(os.environ, MAINLINE_SHELL_LIBDIR=str(staged / "lib/mainline-shell")):
            self.assertEqual(updater.check()["running"], SECOND)
            self.assertEqual(updater.install()["state"], "current")
        self.assertFalse((self.installs / "current").exists())

    def test_signature_and_checksum_are_separately_required(self):
        package = self.signed_release()
        sig = package.with_name(package.name + ".sig")
        original_sig = sig.read_bytes()
        sig.write_bytes(b"corrupt detached package signature")
        with self.assertRaisesRegex(updater.UpdateError, "Signature verification failed.*pkg.tar.zst"):
            updater.install()
        sig.write_bytes(original_sig)
        body = package.read_bytes()
        package.write_bytes(bytes([body[0] ^ 255]) + body[1:])
        with self.assertRaisesRegex(updater.UpdateError, "signed repository checksum"):
            updater.install()
        database_sig = self.channel / "mainline-shell-desktop.db.sig"
        database_sig.write_bytes(b"corrupt detached database signature")
        with self.assertRaisesRegex(updater.UpdateError, r"Signature verification failed.*\.db"):
            updater.check()
        self.assertFalse((self.installs / "current").exists())

    def test_rejects_signed_unsafe_paths_and_dependencies(self):
        self.signed_release()
        updater.install()
        entry = tarfile.TarInfo("usr/share/mainline-shell/bad-link")
        entry.type = tarfile.SYMTYPE
        entry.linkname = "../../../../outside"
        unsafe = self.signed_release(SECOND, entry)
        with self.assertRaisesRegex(updater.UpdateError, "Symlink escapes usr"):
            updater.install()
        unsafe.with_name(unsafe.name + ".sig").unlink()
        entry = tarfile.TarInfo("usr/share/../../../escaped")
        unsafe = self.signed_release(SECOND, entry)
        with self.assertRaisesRegex(updater.UpdateError, "Unsafe path"):
            updater.install()
        unsafe.with_name(unsafe.name + ".sig").unlink()
        self.signed_release(SECOND, depend="zstd>=9999")
        with self.assertRaisesRegex(updater.UpdateError, "missing Arch dependencies.*zstd>=9999"):
            updater.install()
        self.assertEqual((self.installs / "current").readlink(), Path(f"{FIRST}-x86_64"))
        self.assertFalse((self.installs / f"{SECOND}-x86_64").exists())

    def test_native_lock_update_requires_installed_matching_policy(self):
        policy = b"auth include login\naccount include login\n"
        self.signed_release(pam_policy=policy)
        with patch.object(updater, "read_system_pam_policy",
                          side_effect=updater.PolicyError("Install the signed system package first")):
            with self.assertRaisesRegex(updater.UpdateError, "Install the signed system package"):
                updater.install()
        with patch.object(updater, "read_system_pam_policy", return_value=b"different"):
            with self.assertRaisesRegex(updater.UpdateError, "PAM policy differs"):
                updater.install()
        self.assertFalse((self.installs / "current").exists())
        with patch.object(updater, "read_system_pam_policy", return_value=policy):
            self.assertEqual(updater.install()["state"], "pending")
        current = self.installs / "current"
        self.assertFalse((current / "etc").exists())
        self.assertTrue((current / updater.UNLOCK_MEMBER).is_file())

    def test_native_lock_update_rejects_other_system_paths(self):
        entry = tarfile.TarInfo("etc/pam.d/other")
        self.signed_release(entry=entry, pam_policy=b"auth include login\n")
        with self.assertRaisesRegex(updater.UpdateError, "Unexpected path outside usr"):
            updater.install()
        self.assertFalse((self.installs / "current").exists())

    def test_retry_concurrency_and_prevent_downgrade(self):
        self.signed_release()
        updater.install()
        self.signed_release(SECOND)
        with self.assertRaisesRegex(updater.UpdateError, "channel changed"):
            updater.install(expected_version=FIRST)
        with patch.object(updater.os, "replace", side_effect=OSError("injected selector failure")):
            with self.assertRaisesRegex(updater.UpdateError, "injected selector failure"):
                updater.install(expected_version=SECOND)
        self.assertEqual((self.installs / "current").readlink(), Path(f"{FIRST}-x86_64"))
        self.assertTrue((self.installs / f"{SECOND}-x86_64/.verified-package-sha256").is_file())
        with ThreadPoolExecutor(max_workers=2) as pool:
            results = list(pool.map(updater.install, [SECOND, SECOND]))
        self.assertEqual([(result["state"], result["installed"]) for result in results],
                         [("pending", SECOND), ("pending", SECOND)])
        (self.channel / "mainline-shell-desktop.db.tar.gz.sig").unlink()
        (self.channel / "mainline-shell-desktop.db.tar.gz").unlink()
        release = self.channel / f"mainline-shell-desktop-{FIRST}-x86_64.pkg.tar.zst"
        self.run_command("repo-add", "--sign", self.channel / "mainline-shell-desktop.db.tar.gz", release)
        result = updater.install()
        self.assertEqual((result["latest"], result["installed"], result["state"]), (FIRST, SECOND, "pending"))
        self.assertEqual((self.installs / "current").readlink(), Path(f"{SECOND}-x86_64"))


if __name__ == "__main__":
    unittest.main()
