# SPDX-License-Identifier: MIT
"""Offline tests of the native UI recipe transformations and their guards."""

import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import native_ui as ui

ITEMS = {item["source"]: item for item in ui.ITEMS}


def arch_source(item):
    version, release = item["arch"]["version"].rsplit("-", 1)
    return f"""pkgname={item["source"]}
pkgver={version}
pkgrel={release}
arch=(x86_64)
depends=(phosh-osk-provider qrcodegen)
makedepends=(meson)
checkdepends=(xorg-server-xvfb)
source=('git+https://example.invalid')
sha256sums=(SKIP)
prepare() {{ echo git-checkout; }}
build() {{ arch-meson . build; }}
check() {{
  xvfb-run meson test -C build --print-errorlogs
}}
"""


def fedora_source(item):
    version, release = item["fedora"]["version"].rsplit("-", 1)
    check = "%meson_test"
    if item["source"] == "phosh":
        check = "desktop-file-validate shell.desktop\n%{shrink:LC_ALL=C.UTF-8 xvfb-run %meson_test}"
    options = " -Dembed-wlroots=disabled -Dman=true" if item["source"] == "phoc" else ""
    if item["source"] == "chatty":
        check = "LC_ALL=C.UTF-8 xvfb-run sh <<'SH'\n%meson_test\nSH"
    return f"""Name: {item["fedora"]["name"]}
Version: {version}
Release: {release.split(".")[0]}%{{?dist}}
Source0: old.tar.gz
Patch2: 0002-fix-history-test.patch
%description
Release test
%prep
%autosetup -p1
mv generated subprojects/
%conf
%meson{options}
%build
%meson_build
%install
%meson_install
%files
%{{_sysconfdir}}/xdg/autostart/sm.puri.Chatty-daemon.desktop
%{{_datadir}}/glib-2.0/schemas/org.gnome.Calls.gschema.xml
%{{_datadir}}/glib-2.0/schemas/sm.puri.phosh.plugins.ticket-box.gschema.xml
%{{_datadir}}/glib-2.0/schemas/mobi.phosh.plugins.pomodoro.gschema.xml
%{{_libdir}}/phosh/plugins/calendar.plugin
%{{_libdir}}/phosh/plugins/ticket-box.plugin
%{{_libdir}}/phosh/plugins/libphosh-plugin-calendar.so
%{{_libdir}}/phosh/plugins/prefs/libphosh-plugin-prefs-ticket-box.so
%check
{check}
"""


class NativeRecipes(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.work = Path(tmp.name)

    def test_pins(self):
        self.assertEqual(set(ITEMS), {"gnome-calls", "chatty", "phoc", "phosh", "gnome-control-center"})
        self.assertEqual(len(ITEMS), len(ui.ITEMS))
        for name, item in ITEMS.items():
            first, second = ui.fedora_sources(item)
            self.assertTrue(first.startswith("https://dl.fedoraproject.org/"))
            self.assertIn("/45/Everything/source/tree/", first)
            self.assertIn("/data/signed/f577861e/src/", second)
            self.assertEqual(Path(first).name, Path(second).name)
            self.assertRegex(item["fedora"]["sha256"], r"^[0-9a-f]{64}$")
            if "upgrade" in item["fedora"]:
                new = item["fedora"]["upgrade"]
                self.assertEqual(new["version"], "0.59.0")
                self.assertTrue(new["source"].startswith("https://deb.debian.org/debian/pool/"))
                self.assertRegex(new["sha256"], r"^[0-9a-f]{64}$")
            for filename, url, sha in ui.arch_sources(item) if "arch" in item else ():
                self.assertTrue(url.startswith("https://"))
                self.assertEqual(filename, Path(url).name)
                self.assertRegex(sha, r"^[0-9a-f]{64}$")
            self.assertEqual(
                item.get("adapters", []), ["a22x"] if name in ("gnome-calls", "phosh") else []
            )

    def test_fedora_release_and_order(self):
        for item in ui.ITEMS:
            patches = ui.materialize_patches(item, self.work, True)
            spec = ui.fedora_recipe(fedora_source(item), item, patches)
            self.assertIn("%{?dist}.a22x11", spec)
            helper = "%{_libexecdir}/chatty-sim-contacts\n"
            self.assertEqual(spec.count(helper), int(item["source"] == "chatty"))
            self.assertEqual(spec.count("--fuzz=0"), len(patches) + (5 if item.get("unpatched") else 0))
            self.assertEqual(spec.count("%{_datadir}/gnome-calls/\n"), int(item["source"] == "gnome-calls"))
            if "upgrade" in item["fedora"]:
                new = item["fedora"]["upgrade"]
                self.assertIn(f"Version: {new['version']}\n", spec)
                self.assertIn(f"Source0: {Path(new['source']).name}\n", spec)
                self.assertIn(f"%prep\n%setup -q -n {new['directory']}\n", spec)
                self.assertNotIn("mv generated", spec)
            else:
                self.assertLess(spec.index("mv generated"), spec.index("patch --forward"))
            if item.get("unpatched"):
                self.assertEqual(patches, [])
                self.assertEqual(spec.count(" -d subprojects/wlroots-0.20.x -p1\n"), 5)
                self.assertIn("%meson -Dembed-wlroots=enabled -Dwlroots:werror=false -Dman=true --default-library=static\n", spec)
                self.assertIn("%meson_install --skip-subprojects=wlroots\n", spec)
                continue
            self.assertLess(spec.rindex("--fuzz=0"), spec.index("%conf"))
            if item["source"] == "phosh":
                self.assertIn(
                    "%check\ndesktop-file-validate shell.desktop\n"
                    "%{shrink:LC_ALL=C.UTF-8 xvfb-run -a -s '-screen 0 1280x1024x24 -noreset' "
                    "%meson_test} --num-processes 1\n",
                    spec,
                )
                self.assertEqual(spec.count("%meson_test"), 1)
                for name in ("*.plugin", "*.so", "prefs/*.so"):
                    self.assertEqual(spec.count("%{_libdir}/phosh/plugins/" + name + "\n"), 1)
                self.assertEqual(spec.count("schemas/mobi.phosh.plugins.*.gschema.xml\n"), 1)
                self.assertNotIn("sm.puri.phosh.plugins", spec)
                self.assertTrue(spec.startswith("%global _lto_cflags %{nil}\n"))
            elif item["source"] == "chatty":
                self.assertIn("%check\nLC_ALL=C.UTF-8 GDK_DISABLE=vulkan xvfb-run sh <<'SH'\n%meson_test\nSH\n", spec)
            else:
                self.assertIn("%check\n%meson_test", spec)
                self.assertNotIn("-noreset", spec)
            self.assertIn("Source400: a22x-01.patch", spec)

    def test_fedora_phosh_rejects_changed_or_duplicate_check(self):
        item = ITEMS["phosh"]
        source = fedora_source(item)
        for text in (source.replace("xvfb-run", "other-run"), source + source.splitlines()[-1] + "\n"):
            with self.assertRaisesRegex(ValueError, "Unexpected packaging layout"):
                ui.fedora_recipe(text, item, [])

    def test_fedora_chatty_never_joins_worker_twice(self):
        item = ITEMS["chatty"]
        for fedora in (True, False):
            content = b"".join(
                p.read_bytes() for p in ui.materialize_patches(item, self.work, fedora)
            )
            self.assertEqual(content.count(b"g_thread_join (worker)"), 0 if fedora else 2)
            self.assertIn(b"test_history_migration_db (void)", content)
            self.assertIn(b"chatty_sms_lines_v1", content)
        with self.assertRaises(ValueError):
            ui.fedora_recipe(fedora_source(item).replace("Patch2", "Patch3"), item, [])

    def test_signature_is_checked_before_extraction(self):
        for invalid in ("", "Header signature: OK", f"key fingerprint: {ui.FEDORA_KEY}: NOT OK"):
            with (
                patch.object(ui, "fetch"),
                patch.object(subprocess, "check_output", return_value=invalid) as rpm,
            ):
                with self.assertRaisesRegex(ValueError, "signature"):
                    ui.prepare_fedora(ITEMS["phosh"], self.work)
                self.assertEqual(rpm.call_count, 1)
                self.assertEqual(rpm.call_args.args[0][:2], ["rpmkeys", "-Kv"])
                self.assertFalse((self.work / "SOURCES").exists())

    def test_arch_preserves_build_and_checks(self):
        for item in ui.ITEMS:
            if "arch" not in item:
                continue
            patches = ui.materialize_patches(item, self.work, False)
            source = arch_source(item)
            result = ui.arch_recipe(source, item, patches)
            subprocess.run(["bash", "-n"], input=result, text=True, check=True)
            expected = source[source.index("build() {") :]
            if item["source"] == "phosh":
                expected = expected.replace(
                    "xvfb-run meson test -C build --print-errorlogs",
                    "xvfb-run -a -s '-screen 0 1280x1024x24 -noreset' "
                    "meson test -C build --print-errorlogs --num-processes 1",
                )
            self.assertTrue(result.endswith(expected))
            self.assertIn("arch=(aarch64)", result)
            self.assertIn("pkgrel=" + item["arch"]["version"].split("-")[1] + ".11\n", result)
            self.assertNotIn("git+", result)
            self.assertNotIn("SKIP", result)
            self.assertNotIn("git-checkout", result)
            self.assertEqual(result.count("--fuzz=0"), len(patches))
            self.assertEqual(result.count("'phosh.pam'"), int(item["source"] == "phosh"))
            for entry in patches:
                self.assertIn(ui.bp.sha(entry), result)

    def test_arch_phosh_rejects_changed_check(self):
        item = ITEMS["phosh"]
        source = arch_source(item)
        with self.assertRaisesRegex(ValueError, "Unexpected packaging layout"):
            ui.arch_recipe(source.replace("xvfb-run", "other-run"), item, [])

    def test_arch_providers(self):
        item = ITEMS["phosh"]
        (self.work / "PKGBUILD").write_text(arch_source(item))
        with patch.object(ui, "fetch"):
            self.assertEqual(
                ui.prepare_arch(item, self.work),
                {"stevia", "qrcodegen-cmake", "meson", "xorg-server-xvfb"},
            )

    def test_packaging_drift_is_an_error(self):
        item = ITEMS["gnome-calls"]
        for field in ("pkgrel", "pkgname", "pkgver", "arch"):
            with self.assertRaises(ValueError):
                ui.arch_recipe(arch_source(item).replace(field + "=", "obsolete="), item, [])
        for field in ("Name:", "Version:", "%prep"):
            with self.assertRaises(ValueError):
                ui.fedora_recipe(fedora_source(item).replace(field, "different"), item, [])
        with self.assertRaises(ValueError):
            ui.replace_once("Release:\nRelease:\n", "^Release:", "skip")

    def test_local_input_is_verified(self):
        file = self.work / "source.tar.xz"
        file.write_text("changed")
        with patch.object(ui.bp, "checked_download") as download, self.assertRaises(ValueError):
            ui.fetch([], file, "0" * 64)
        download.assert_not_called()
        link = self.work / "symlink"
        link.symlink_to(file)
        with self.assertRaises(ValueError):
            ui.fetch([], link, ui.bp.sha(file))

    def test_no_host_build_or_install(self):
        for target in ("fedora-45", "archlinuxarm"):
            for mode in ("build", "install"):
                result = subprocess.run(
                    ["bash", ui.HERE / "container.sh", target, mode],
                    env={"PATH": "/usr/bin:/bin"},
                    capture_output=True,
                    text=True,
                )
                self.assertEqual(result.returncode, 2)
                self.assertIn("disposable", result.stderr)


if __name__ == "__main__":
    unittest.main()
