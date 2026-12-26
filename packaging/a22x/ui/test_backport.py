"""Offline checks for the distro recipes. No admin access or package manager."""
from importlib.util import module_from_spec, spec_from_file_location
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
SPEC = spec_from_file_location('backport_build', HERE / 'backport-build.py')
bp = module_from_spec(SPEC)
SPEC.loader.exec_module(bp)


class Recipes(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.debian = self.root / 'debian'
        self.debian.mkdir()

    def test_chain(self):
        for path in (HERE / 'chains').glob('*.json'):
            chain = json.loads(path.read_text())
            names = [entry['source'] for entry in chain['chain']]
            self.assertEqual(len(names), len(set(names)))
            self.assertEqual(path.stem, chain['target'])
            self.assertEqual([entry['source'] for entry in chain['chain']
                              if entry.get('trixie_purple')],
                             ['chatty'] if path.stem == 'debian-13' else [])
            self.assertLess(names.index('phosh-file-selector'), names.index('xdg-desktop-portal-phosh'))
            self.assertLess(names.index('xdg-desktop-portal-phosh'), names.index('phosh-mobile-settings'))
            self.assertLess(names.index('phosh-osk-stevia'), names.index('phosh-mobile-settings'))
            for package in ('phosh', 'gnome-calls', 'chatty', 'phosh-mobile-settings',
                            'xdg-desktop-portal-phosh', 'pfs-common'):
                self.assertIn(package, chain['install'])
            for item in chain['chain']:
                self.assertRegex(item['dsc_sha256'], r'^[0-9a-f]{64}$')
                self.assertIn(item['archive'], bp.MIRRORS)
                files = list(bp.patch_files(item))
                if item['source'] in ('chatty', 'gnome-calls', 'phosh') or item.get('patches'):
                    self.assertTrue(files)
                self.assertEqual(len(files), len(set(files)))
                self.assertTrue(all(f.is_file() for f in files))
            phoc = chain['chain'][names.index('phoc')]
            if path.stem == 'debian-13':
                self.assertEqual(phoc['patches'], 'phoc-trixie')
                self.assertEqual({p for p in chain['install'] if '/' in p},
                                 {p + '/trixie-backports' for p in
                                  ('libwayland-client0', 'libwayland-egl1', 'libwayland-server0',
                                   'libxkbcommon0', 'libxkbcommon-x11-0', 'libxkbregistry0',
                                   'pipewire', 'pipewire-bin', 'pipewire-pulse', 'pipewire-alsa',
                                   'pipewire-audio', 'libpipewire-0.3-0t64', 'libpipewire-0.3-modules',
                                   'libspa-0.2-modules', 'libspa-0.2-bluetooth', 'wireplumber',
                                   'libwireplumber-0.5-0')})
                self.assertLess(names.index('libsoup3'), names.index('phosh-osk-stevia'))
                self.assertIn('libsoup-3.0-0', chain['install'])
                # GTK 4.22.4 explicitly breaks Control Center versions below 1:50~.
                for name in ('blueprint-compiler', 'gsettings-desktop-schemas'):
                    self.assertLess(names.index(name), names.index('gnome-control-center'))
                self.assertIn('gsettings-desktop-schemas', chain['install'])
                for item in chain['chain'][-3:]:
                    self.assertEqual(item['archive'], 'debian')
                    self.assertRegex(item['snapshot'], r'^[0-9]{8}T[0-9]{6}Z$')
                self.assertNotIn('glycin', names)
                self.assertNotIn('gdk-pixbuf', names)
                self.assertLess(names.index('gtk4'), names.index('libadwaita-1'))
                self.assertLess(names.index('libadwaita-1'), names.index('phosh-file-selector'))
                self.assertEqual(chain['bd_rename']['libevince-gtk3-dev'], 'libevince-dev')
                self.assertEqual(chain['bd_rename']['gir1.2-gcr-3-dev'], 'gir1.2-gcr-3')
            else:
                self.assertFalse(any('/' in p for p in chain['install']))
                self.assertNotIn('libsoup3', names)
                self.assertNotIn('patches', phoc)
                self.assertNotIn('libevince-gtk3-dev', chain['bd_rename'])
                self.assertNotIn('gir1.2-gcr-3-dev', chain['bd_rename'])

    def test_native_wwan_panels(self):
        source = 'gnome-control-center'
        upstream = list(bp.patch_files({'source': source}))

        def verify_panel(stack, layer):
            self.assertEqual(len(stack), 28 + (37 if layer == "51" else 0))
            self.assertEqual([p.name for p in stack[13:]], [
                f'0014-wwan-verified-data-preference-{layer}.patch',
                f'0015-wwan-coherent-data-families-{layer}.patch',
                f'0016-wwan-explain-data-selection-{layer}.patch',
                f'0017-wwan-negotiate-data-policy-{layer}.patch',
                f'0018-wwan-clarify-ipv6-support-{layer}.patch',
                f'0019-wwan-confirm-data-lines-{layer}.patch',
                f'0020-wwan-start-policy-promptly-{layer}.patch',
                f'0022-wwan-align-line-authority-header-with-calls-{layer}.patch',
                f'0023-wwan-explain-data-profiles-that-cannot-be-told-apart-{layer}.patch',
                f'0024-wwan-order-access-points-by-fit-to-the-sim-{layer}.patch',
                f'0025-wwan-keep-manual-network-search-results-current-{layer}.patch',
                f'0026-wwan-show-chosen-allowed-and-actual-technology-{layer}.patch',
                f'0027-wwan-show-ims-registration-of-the-line-{layer}.patch',
                f'0028-wwan-keep-data-settings-fixed-during-a-call-{layer}.patch',
                f'0029-wwan-say-when-a-data-line-switch-did-not-happen-{layer}.patch',
            ] + (['0035-wwan-stack-the-line-switcher-and-keep-short-values-visible-51.patch', '0036-wwan-draw-sim-colour-marks-without-a-font-51.patch', 'g01-wwan-line-services-51.patch', '0030-wwan-manage-incoming-rules-51.patch', '0031-wwan-add-rules-for-part-of-a-sender-and-for-words-51.patch', '0032-wwan-offer-rejecting-calls-only-as-a-saved-intention-51.patch', '0033-wwan-manage-the-voicemail-number-of-each-sim-51.patch', '0034-wwan-choose-incoming-call-sound-per-sim-card-51.patch', '0037-po-incoming-call-sound-uk-de-51.patch', '0038-wwan-confirm-the-network-mode-and-offer-5g-and-2g-switches-51.patch', '0039-wwan-say-how-calls-and-messages-of-each-sim-work-now-51.patch', '0040-wwan-keep-a-network-mode-chosen-during-a-call-51.patch', '0041-wwan-follow-the-own-number-of-the-present-card-51.patch', '0042-wwan-show-and-choose-wi-fi-calling-of-each-sim-51.patch', '0043-wwan-find-wi-fi-calling-in-the-search-51.patch', '0044-wwan-rules-for-callers-outside-the-contacts-51.patch', '0045-wwan-say-when-a-sim-has-the-data-in-place-of-another-51.patch', '0046-wwan-tell-the-real-state-of-wi-fi-calling-51.patch', '0050-wwan-show-the-chosen-network-mode-apart-from-the--51.patch', '0051-wwan-see-the-calls-which-ModemManager-really-publ-51.patch', '0052-wwan-one-page-for-a-SIM-and-one-profile-51.patch', '0053-po-Texts-of-the-mobile-network-page-51.patch', '0054-wwan-the-data-of-the-other-SIM-with-consent-51.patch', '0055-network-start-the-hotspot-on-5-GHz-else-on-2.4-51.patch', '0056-po-Texts-of-the-other-SIM-and-of-the-hotspot-51.patch', '0057-network-one-Wi-Fi-page-with-the-hotspot-on-it-51.patch', '0058-po-Texts-of-the-Wi-Fi-page-51.patch', '0059-notifications-which-calls-ring-in-Do-Not-Disturb-51.patch', '0060-network-One-airplane-mode-and-no-password-in-sight-51.patch', '0061-sound-Names-of-the-parts-of-a-phone-51.patch', '0062-po-Texts-of-airplane-mode-the-code-and-sound-51.patch', '0063-wwan-save-the-ring-of-a-SIM-for-its-card-51.patch', '0064-wwan-survive-that-the-SIM-cards-leave-51.patch', '0065-wwan-say-that-the-modem-has-stopped-51.patch', '0065b-wwan-PIN-and-PUK-of-both-SIM-cards-51.patch', '0065c-wwan-promise-nothing-about-a-refused-code-51.patch', '0065d-wwan-the-pin-button-leaves-the-keyboard-open-51.patch'] if layer == '51' else []))
            verify_lines(stack)

        def verify_lines(stack):
            for path in stack:
                self.assertTrue(path.resolve().is_relative_to(HERE / 'patches'))
                for line in path.read_text().splitlines():
                    if line.startswith('+'):
                        for fixed in ('/Modem/0', '/Modem/1', '/SIM/1', 'a22x-slot2', 'a22x-ipc1'):
                            self.assertNotIn(fixed, line)

        verify_panel(upstream, '51')
        verify_panel(list(bp.patch_files({'source': source, 'patches': source + '-48'})), '48')
        for distro, version in (('debian-13', '50'), ('ubuntu-26.04', '50')):
            chain = json.loads((HERE / 'chains' / (distro + '.json')).read_text())
            panels = [item for item in chain['chain'] if item['source'] == source]
            self.assertEqual(len(panels), 1)
            panel = panels[0]
            self.assertTrue(panel['version'].startswith('1:' + version + '.'))
            self.assertEqual(panel['patches'], source + '-50' + ('-ubuntu' if distro.startswith('ubuntu') else ''))
            self.assertIn(source, chain['install'])
            self.assertIn(source + '-data', chain['install'])
            # One patch: the state of the series for 51, merged into 50.3. It names the series it was made from.
            patches = list(bp.patch_files(panel))
            self.assertEqual([p.name for p in patches], ['0001-a22x-settings-of-51.2.1-on-50.3.patch'])
            text = patches[0].read_text()
            series = hashlib.sha256(b''.join(p.read_bytes() for p in upstream)).hexdigest()
            self.assertEqual(text.count('\nSeries-51: ' + series + '\n'), 1)
            verify_lines(patches)
            for name in ('wwan/cc-wwan-state-watch.c', 'wwan/cc-wwan-wifi-calling.c', 'wwan/cc-wwan-volte-entry.c',
                         'network/hotspot-start.h', 'sound/cc-sound-names.h'):
                self.assertIn('\n+++ b/panels/' + name + '\n', text)
            self.assertNotIn('\n<<<<<<< ', text)
            self.assertNotIn('\n+<<<<<<< ', text)

    def test_sounds_of_calls_are_packed(self):
        (self.root / 'debian/control').write_text('Source: gnome-calls\n')
        listing = self.root / 'debian/gnome-calls.install'
        listing.write_text('/usr/bin\n/usr/share/glib-2.0/schemas/org.gnome.Calls.gschema.xml\n')
        item = {'source': 'gnome-calls', 'adapters': ['a22x']}
        bp.adapt_packaging(self.root, item, {})
        self.assertEqual(listing.read_text().splitlines()[-1], '/usr/share/gnome-calls')
        with self.assertRaisesRegex(ValueError, 'file list'):
            bp.adapt_packaging(self.root, item, {})

    def test_local_patch_roundtrip(self):
        stack = self.root / '.pc/applied-patches'
        stack.parent.mkdir()
        original = 'debian/keyboard.patch\nubuntu/panel.patch\n'
        stack.write_text(original)
        patches = [self.root / name for name in ('one.patch', 'two.patch')]
        for p in patches:
            p.write_text('test')

        def quilt(*args, cwd):
            self.assertEqual(cwd, self.root)
            self.assertEqual(args[:3], ('env', 'QUILT_PATCHES=debian/patches', 'quilt'))
            if args[3] == 'push':
                self.assertEqual(args[4:], ('--fuzz=0', '2'))
                stack.write_text(original + 'a22x/one.patch\na22x/two.patch\n')
            else:
                self.assertEqual(args[3:], ('pop', '2'))
                stack.write_text(original)

        with patch.object(bp, 'run', side_effect=quilt):
            bp.patch_source(self.root, patches)
        self.assertEqual(stack.read_text(), original)

    def test_distribution_patch_is_never_popped(self):
        p = self.root / 'one.patch'
        p.write_text('test')
        with patch.object(bp, 'run') as command, self.assertRaises(ValueError):
            bp.patch_source(self.root, [p])
        self.assertEqual(command.call_count, 1)

    def test_snapshot_origin_and_digests(self):
        item = {'source': 'blueprint-compiler', 'version': '1-1', 'archive': 'debian',
                'snapshot': '20260401T203133Z', 'dsc_sha256': 'c' * 64}
        dsc = self.root / 'blueprint-compiler_1-1.dsc'
        dsc.write_text('Source: blueprint-compiler\nVersion: 1-1\nChecksums-Sha256:\n '
                       + 'd' * 64 + ' 30 foo.tar.xz\n')
        base = 'https://snapshot.debian.org/archive/debian/20260401T203133Z/pool/main/b/blueprint-compiler/'
        with patch.object(bp, 'checked_download') as download, patch.object(bp, 'run'):
            bp.extract(item, self.root)
            self.assertEqual(download.call_count, 2)
            download.assert_any_call([base + dsc.name], dsc, 'c' * 64)
            download.assert_any_call([base + 'foo.tar.xz'], self.root / 'foo.tar.xz', 'd' * 64, 30)
            for change in ({'archive': 'ubuntu'}, {'snapshot': '../latest'}):
                with self.assertRaises(ValueError):
                    bp.extract(dict(item, **change), self.root)
            self.assertEqual(download.call_count, 2)

    def test_development_dependency_mapping(self):
        p = self.debian / 'control'
        p.write_text('Source: foo\nBuild-Depends: libhandy-dev, libhandy-dev-extra\n\n'
                     'Package: foo-dev\nDepends: libhandy-dev, libhandy-1-dev\n')
        bp.adapt_packaging(self.root, {}, {'libhandy-dev': 'libhandy-1-dev'})
        self.assertIn('libhandy-dev-extra', p.read_text())
        self.assertEqual(p.read_text().count('libhandy-1-dev'), 3)

    def test_trixie_preserves_chatty_xmpp(self):
        item = {'source': 'chatty', 'version': '0.8.9-2', 'trixie_purple': True}
        control = self.debian / 'control'
        rules = self.debian / 'rules'
        control.write_text('Source: chatty\nBuild-Depends:\n libphonenumber-dev,\n\n'
                           'Package: chatty\nDepends: ${shlibs:Depends}\n')
        rules.write_text('MESON_OPTS = -Dpurple=disabled\n'
                         'override_dh_shlibdeps:\n\tdh_shlibdeps -l/usr/lib/purple-2\n')
        bp.adapt_packaging(self.root, item, {})
        self.assertIn(' libpurple-dev (>= 2.14.9),', control.read_text())
        self.assertIn('Depends: ${shlibs:Depends}', control.read_text())
        self.assertIn('-Dpurple=enabled', rules.read_text())
        self.assertIn('pkg-config --variable=plugindir purple', rules.read_text())

    def test_chatty_xmpp_rejects_packaging_drift(self):
        item = {'source': 'chatty', 'version': '0.8.9-2', 'trixie_purple': True}
        control = self.debian / 'control'
        rules = self.debian / 'rules'
        text = 'Build-Depends:\n libphonenumber-dev,\n'
        options = 'MESON_OPTS = -Dpurple=disabled\n'
        deps = '\tdh_shlibdeps -l/usr/lib/purple-2\n'
        for candidate, source, recipe in (
                (dict(item, source='other'), text, options + deps),
                (dict(item, version='0.8.10'), text, options + deps),
                (item, text + text, options + deps), (item, text, deps),
                (item, text, options), (item, text + ' libpurple-dev,\n', options + deps)):
            control.write_text(source)
            rules.write_text(recipe)
            with self.assertRaises(ValueError):
                bp.adapt_packaging(self.root, candidate, {})
            self.assertEqual((control.read_text(), rules.read_text()), (source, recipe))

    def test_changed_gtk_requirement_stops_build(self):
        (self.debian / 'control').write_text('Build-Depends: libgst (>= 1.30)')
        with self.assertRaises(ValueError):
            bp.adapt_packaging(self.root, {'build_dep_versions': {'libgst': ['1.28', '1.26']}}, {})

    def test_cargo_keeps_binary_dependencies_and_locks(self):
        control = self.debian / 'control'
        control.write_text('Source: test\nBuild-Depends:\n cargo,\n librust-gio-dev,\n meson,\n\n'
                           'Package: test\nDepends: pfs-common\n')
        bp.adapt_packaging(self.root,
                           {'source': 'phosh-file-selector', 'cargo_locks': ['Cargo.lock']}, {})
        self.assertNotIn('librust-', control.read_text())
        self.assertIn('rustc (>= 1.92)', control.read_text())
        self.assertIn('Depends: pfs-common', control.read_text())
        self.assertIn('CARGO_NET_OFFLINE = true', (self.debian / 'rules').read_text())
        self.assertNotIn('rm -f', (self.debian / 'rules').read_text())

    def test_pinned_input(self):
        src = self.root / 'x.dsc'
        item = {'source': 'test', 'version': '2'}
        header = 'Source: test\nVersion: 2\nChecksums-Sha256:\n ' + 'a' * 64
        src.write_text(header + ' 4 test.orig.tar.gz\n')
        self.assertEqual(list(bp.source_files(src, item)), [('test.orig.tar.gz', 'a' * 64, 4)])
        with self.assertRaises(ValueError):
            list(bp.source_files(src, dict(item, version='3')))
        src.write_text(header + ' 4 ../outside\n')
        with self.assertRaises(ValueError):
            list(bp.source_files(src, item))

    def test_checksum_error_stops_before_second_mirror(self):
        with patch.object(bp.urllib.request, 'urlopen') as fetch:
            data = fetch.return_value.__enter__.return_value
            data.url = 'https://mirror.example/item'
            data.read.side_effect = [b'changed', b'']
            with self.assertRaises(ValueError):
                bp.checked_download(['first', 'second'], self.root / 'x', 'a' * 64, 7)
            fetch.assert_called_once()

    def test_cache_integrity(self):
        path = self.root / 'sample.deb'
        path.write_bytes(b'current')
        (self.root / 'outputs.json').write_text(json.dumps({path.name: bp.sha(path)}))
        (self.root / 'old.deb').write_bytes(b'stale')
        self.assertEqual(bp.cached_files(self.root), [path])
        path.write_bytes(b'corrupt')
        self.assertFalse(bp.cached_files(self.root))
        path.unlink()
        self.assertFalse(bp.cached_files(self.root))

    def test_dependent_caches_change_with_prefix(self):
        path = self.root / 'change.patch'
        path.write_bytes(b'first')
        a = bp.cache_key('root', {'version': 1}, [path])
        path.write_bytes(b'second')
        b = bp.cache_key('root', {'version': 1}, [path])
        self.assertNotEqual(bp.cache_key(a, {'version': 2}, []),
                            bp.cache_key(b, {'version': 2}, []))

    def test_phosh_mobile_line_patches(self):
        generic = list(bp.patch_files({'source': 'phosh'}))
        adapted = list(bp.patch_files({'source': 'phosh', 'adapters': ['a22x']}))
        self.assertEqual(len(generic), 7)
        self.assertEqual(len(adapted), 94)
        self.assertEqual([patch.name for patch in adapted[-59:]], [
            '0036-a22x-show-mobile-data-in-cellular-quick-settings.patch',
            '0037-a22x-choose-verified-call-and-sms-defaults.patch',
            '0038-a22x-announce-visible-call-state.patch',
            '0039-a22x-test-wwan-info-modem-replacement.patch',
            '0040-a22x-hide-unavailable-call-audio-routes.patch',
            '0041-a22x-fit-cellular-captions-in-narrow-quick-settings.patch',
            '0042-a22x-show-active-data-line-and-open-wwan-settings.patch',
            '0043-a22x-refresh-audio-devices-on-mixer-loss.patch',
            '0044-a22x-show-voicemail-on-verified-lines.patch',
            '0045-a22x-translate-sim-preferences-uk-de.patch',
            '0046-a22x-check-wwan-test-line-bounds.patch',
            '0047-a22x-keep-voicemail-state-with-reordered-modems.patch',
            '0048-a22x-show-proximity-fader-only-for-answered-calls.patch',
            '0051-a22x-reset-keypad-button-state-after-touch.patch',
            '0052-a22x-reset-keypad-state-when-touch-sequence-is-taken-over.patch',
            '0053-a22x-reset-call-screen-button-state-after-touch.patch',
            '0054-a22x-do-not-flag-the-line-without-data-as-failed.patch',
            '0055-a22x-automatic-high-contrast-keeps-the-user-theme.patch',
            '0049-a22x-silence-or-decline-an-incoming-call-with-the-keys.patch',
            '0050-a22x-calls-answer-end-or-decline-with-the-headset-hook-ke.patch',
            '0056-a22x-raise-the-automatic-high-contrast-threshold.patch',
            '0057-a22x-paint-the-primary-color-when-there-is-no-background-image.patch',
            '0058-a22x-high-contrast-rings-only-on-real-buttons.patch',
            '0059-a22x-turn-on-data-of-the-chosen-sim.patch',
            '0060-a22x-calls-decide-what-a-key-does-on-a-ringing-call-in-th.patch',
            '0061-a22x-calls-answer-a-call-with-the-volume-up-key.patch',
            '0062-a22x-calls-end-a-call-with-the-power-button.patch',
            '0063-a22x-show-which-line-calls-over-wi-fi.patch',
            '0064-a22x-quick-setting-for-wi-fi-calling.patch',
            '0065-a22x-call-display-hold-resume-and-swap-a-call-on-the-lock.patch',
            '0066-a22x-data-tile-uses-the-card-that-is-present.patch',
            '0068-a22x-show-the-real-state-of-wi-fi-calling.patch',
            '0070-a22x-offer-the-data-of-the-SIM-of-a-call.patch',
            '0071-a22x-start-the-hotspot-on-5-GHz-else-on-2.4-GHz.patch',
            '0072-a22x-Do-not-disturb-returns-to-the-profile-from-befo.patch',
            '0073-a22x-one-Wi-Fi-for-all-interfaces-of-a-chip.patch',
            '0074-a22x-tiles-which-say-what-they-are.patch',
            '0075-a22x-from-the-tile-to-the-settings-of-Do-not-disturb.patch',
            '0076-a22x-one-plane-for-airplane-mode-and-its-end-from-th.patch',
            '0077-a22x-one-word-for-one-thing.patch',
            '0078-a22x-an-emergency-call-from-the-page-with-the-passco.patch',
            '0079-a22x-one-sign-for-each-line-while-the-cards-change.patch',
            '0080-a22x-the-emergency-button-also-when-the-phone-starts.patch',
            '0081-a22x-tests-wait-for-what-the-bus-brings.patch',
            '0082-a22x-export-what-the-Wi-Fi-calling-quick-setting-nee.patch',
            '0083-a22x-say-that-the-modem-has-stopped.patch',
            '0083b-a22x-ask-for-the-PIN-and-the-PUK-of-each-SIM-card.patch',
            '0085-a22x-turn-a-locked-screen-off-that-nobody-touches.patch',
            '0086-a22x-let-an-emergency-call-from-the-lock-screen-wait.patch',
            '0086b-a22x-keep-the-screen-on-for-an-alarm.patch',
            '0086c-a22x-let-the-power-key-always-turn-the-screen-on.patch',
            '0086d-a22x-say-no-data-only-about-the-sim-which-should-have-it.patch',
            '0086e-a22x-change-the-input-method-of-an-entry-only-without-the-focus.patch',
            '0086f-a22x-show-all-of-the-text-about-the-tries.patch',
            '0086g-a22x-nothing-moves-while-the-code-of-a-sim-card-is-entered.patch',
            '0086h-a22x-test-the-entries-for-the-puk-as-fingers-find-them.patch',
            '0086i-a22x-hide-the-keyboard-of-the-lock-screen-without-a-crash.patch',
            '0086j-a22x-keep-the-timeout-of-the-locked-screen-internal.patch',
            '0086k-a22x-link-the-stubs-of-the-mobile-network-test-first.patch',
        ])
        self.assertTrue(all(patch not in generic for patch in adapted[-57:]))

    def test_contact_draft_patches(self):
        generic = list(bp.patch_files({'source': 'gnome-calls'}))
        calls = list(bp.patch_files({'source': 'gnome-calls', 'adapters': ['a22x']}))
        chatty = list(bp.patch_files({'source': 'chatty'}))
        self.assertEqual(len(calls), 194)
        self.assertEqual(len(chatty), 60)
        self.assertEqual(calls[-92].name,
                         '0104-a22x-keep-contact-drafts-bound-to-the-current-owner.patch')
        self.assertNotIn(calls[-92], generic)
        self.assertEqual(calls[-91].name,
                         '0105-a22x-apply-verified-incoming-silence.patch')
        self.assertNotIn(calls[-91], generic)
        self.assertEqual(calls[-90].name,
                         '0106-a22x-edit-incoming-call-sound-from-history.patch')
        self.assertNotIn(calls[-90], generic)
        self.assertEqual(calls[-89].name,
                         '0107-a22x-keep-cancelled-sip-answers-closed.patch')
        self.assertNotIn(calls[-89], generic)
        self.assertEqual(calls[-88].name,
                         '0108-a22x-check-the-sip-context-after-repeated-dispose.patch')
        self.assertNotIn(calls[-88], generic)
        self.assertEqual(calls[-87].name,
                         '0109-a22x-cover-copied-plugin-and-codec-lists.patch')
        self.assertNotIn(calls[-87], generic)
        self.assertEqual(calls[-86].name,
                         '0110-a22x-read-the-current-autoload-list-on-notify.patch')
        self.assertNotIn(calls[-86], generic)
        self.assertEqual(calls[-85].name,
                         '0111-a22x-do-not-open-a-screen-for-an-ended-call.patch')
        self.assertNotIn(calls[-85], generic)
        self.assertEqual(calls[-84].name,
                         '0112-a22x-report-a-caller-hidden-by-another-conversation.patch')
        self.assertNotIn(calls[-84], generic)
        self.assertEqual(calls[-83].name,
                         '0113-a22x-start-a-call-while-the-line-map-is-read-again.patch')
        self.assertNotIn(calls[-83], generic)
        self.assertEqual(calls[-82].name,
                         '0114-a22x-say-that-a-caller-came-before-the-new-call-was-.patch')
        self.assertNotIn(calls[-82], generic)
        self.assertEqual(calls[-81].name,
                         '0115-a22x-call-ui-announce-and-read-out-the-call-state.patch')
        self.assertNotIn(calls[-81], generic)
        self.assertEqual(calls[-80].name,
                         '0116-a22x-call-ui-let-applications-tint-the-call-screen.patch')
        self.assertNotIn(calls[-80], generic)
        self.assertEqual(calls[-79].name,
                         '0117-a22x-call-ui-long-press-on-the-keypad-for-pause-wait-and-.patch')
        self.assertNotIn(calls[-79], generic)
        self.assertEqual(calls[-78].name,
                         '0118-a22x-calls-send-the-part-after-a-pause-or-wait-character-.patch')
        self.assertNotIn(calls[-78], generic)
        self.assertEqual(calls[-77].name,
                         '0119-a22x-calls-speed-dial-from-the-dial-pad.patch')
        self.assertNotIn(calls[-77], generic)
        self.assertEqual(calls[-76].name,
                         '0120-a22x-calls-search-the-call-history.patch')
        self.assertNotIn(calls[-76], generic)
        self.assertEqual(calls[-75].name,
                         '0121-a22x-calls-total-talk-time-with-a-resettable-counter.patch')
        self.assertNotIn(calls[-75], generic)
        self.assertEqual(calls[-74].name,
                         '0122-a22x-calls-remind-the-user-to-call-back-a-missed-call.patch')
        self.assertNotIn(calls[-74], generic)
        self.assertEqual(calls[-73].name,
                         '0123-a22x-call-ui-add-a-button-that-stops-the-ringer-of-an-inc.patch')
        self.assertNotIn(calls[-73], generic)
        self.assertEqual(calls[-72].name,
                         '0124-a22x-calls-tint-the-call-screen-with-the-colour-of-the-SI.patch')
        self.assertNotIn(calls[-72], generic)
        self.assertEqual(calls[-71].name,
                         '0125-a22x-calls-choose-the-missed-call-reminder-in-the-main-me.patch')
        self.assertNotIn(calls[-71], generic)
        self.assertEqual(calls[-70].name,
                         '0126-a22x-calls-assign-speed-dial-digits-and-create-contact-sh.patch')
        self.assertNotIn(calls[-70], generic)
        self.assertEqual(calls[-69].name,
                         '0127-a22x-tests-render-the-call-screens-and-the-history-at-360.patch')
        self.assertNotIn(calls[-69], generic)
        self.assertEqual(calls[-68].name,
                         '0128-a22x-tests-check-the-speed-dial-assignment-dialog.patch')
        self.assertNotIn(calls[-68], generic)
        self.assertEqual(calls[-67].name,
                         '0129-a22x-tests-check-the-missed-call-reminder-menu.patch')
        self.assertNotIn(calls[-67], generic)
        self.assertEqual(calls[-66].name,
                         '0130-a22x-tests-check-that-the-origin-colour-reaches-the-call-.patch')
        self.assertNotIn(calls[-66], generic)
        self.assertEqual(calls[-65].name,
                         '0131-a22x-tests-print-a-stack-trace-when-a-test-crashes.patch')
        self.assertNotIn(calls[-65], generic)
        self.assertEqual(calls[-64].name,
                         '0132-a22x-history-Show-calls-which-another-number-forwarded.patch')
        self.assertNotIn(calls[-64], generic)
        self.assertEqual(calls[-63].name,
                         '0133-a22x-mm-Mark-forwarded-calls-and-explain-network-not.patch')
        self.assertNotIn(calls[-63], generic)
        self.assertEqual(calls[-62].name,
                         '0134-a22x-mm-call-Tell-the-user-when-the-other-side-holds-a-Vo.patch')
        self.assertNotIn(calls[-62], generic)
        self.assertEqual(calls[-61].name,
                         '0135-a22x-ring-Play-a-sound-and-vibration-chosen-per-SIM-.patch')
        self.assertNotIn(calls[-61], generic)
        self.assertEqual(calls[-60].name,
                         '0136-a22x-tests-check-that-the-silence-button-and-the-sound-of.patch')
        self.assertNotIn(calls[-60], generic)
        self.assertEqual(calls[-59].name,
                         '0137-a22x-voicemail-Use-the-number-which-the-mobile-service-ke.patch')
        self.assertNotIn(calls[-59], generic)
        self.assertEqual(calls[-58].name,
                         '0138-a22x-voicemail-Open-the-settings-of-exactly-this-line.patch')
        self.assertNotIn(calls[-58], generic)
        self.assertEqual(calls[-57].name,
                         '0139-a22x-voicemail-Translate-to-German.patch')
        self.assertNotIn(calls[-57], generic)
        self.assertEqual(calls[-56].name,
                         '0140-a22x-show-a-new-call-at-once-and-let-the-user-hang-u.patch')
        self.assertNotIn(calls[-56], generic)
        self.assertEqual(calls[-55].name,
                         '0141-a22x-tests-a-tap-on-a-call-button-must-not-leave-it-focus.patch')
        self.assertNotIn(calls[-55], generic)
        self.assertEqual(calls[-54].name,
                         '0142-a22x-call-ui-do-not-take-the-focus-when-a-call-button-is-.patch')
        self.assertNotIn(calls[-54], generic)
        self.assertEqual(calls[-53].name,
                         '0143-a22x-history-Mark-a-caller-refused-by-a-rule-of-the-user.patch')
        self.assertNotIn(calls[-53], generic)
        self.assertEqual(calls[-52].name,
                         '0144-a22x-call-window-Offer-a-second-call-on-the-line-of-the-c.patch')
        self.assertNotIn(calls[-52], generic)
        self.assertEqual(calls[-51].name,
                         '0145-a22x-say-in-plain-words-that-an-emergency-call-is-no.patch')
        self.assertNotIn(calls[-51], generic)
        self.assertEqual(calls[-50].name,
                         '0146-a22x-tests-check-the-silence-button-and-the-SIM-sound-of-.patch')
        self.assertNotIn(calls[-50], generic)
        self.assertEqual(calls[-49].name,
                         '0147-a22x-tests-cancelling-a-second-call-leaves-the-conversati.patch')
        self.assertNotIn(calls[-49], generic)
        self.assertEqual(calls[-48].name,
                         '0148-a22x-tests-declare-the-signals-of-the-crash-trace-first.patch')
        self.assertNotIn(calls[-48], generic)
        self.assertEqual(calls[-47].name,
                         '0149-a22x-tests-run-the-prompt-and-the-missed-call-reminder-th.patch')
        self.assertNotIn(calls[-47], generic)
        self.assertEqual(calls[-46].name,
                         '0150-a22x-calls-give-a-contact-s-number-its-own-call-screen-co.patch')
        self.assertNotIn(calls[-46], generic)
        self.assertEqual(calls[-45].name,
                         '0151-a22x-calls-suggest-numbers-for-an-empty-speed-dial-digit.patch')
        self.assertNotIn(calls[-45], generic)
        self.assertEqual(calls[-44].name,
                         '0152-a22x-calls-ask-before-an-outdated-shortcut-calls-a-number.patch')
        self.assertNotIn(calls[-44], generic)
        self.assertEqual(calls[-43].name,
                         '0153-a22x-calls-offer-the-shell-s-keys-for-answering-and-endin.patch')
        self.assertNotIn(calls[-43], generic)
        self.assertEqual(calls[-42].name,
                         '0154-a22x-notifier-wait-for-the-number-of-an-outgoing-call.patch')
        self.assertNotIn(calls[-42], generic)
        self.assertEqual(calls[-41].name,
                         '0155-a22x-calls-say-why-an-unanswered-call-ended-for-another-c.patch')
        self.assertNotIn(calls[-41], generic)
        self.assertEqual(calls[-40].name,
                         '0156-a22x-mm-name-the-call-from-the-server-of-a-conference.patch')
        self.assertNotIn(calls[-40], generic)
        self.assertEqual(calls[-39].name,
                         '0157-a22x-contacts-choose-favourites-in-the-list-of-contacts.patch')
        self.assertNotIn(calls[-39], generic)
        self.assertEqual(calls[-38].name,
                         '0158-a22x-contacts-show-the-contacts-called-most-often.patch')
        self.assertNotIn(calls[-38], generic)
        self.assertEqual(calls[-37].name,
                         '0159-a22x-tests-check-the-new-pages-at-360-px-in-three-languag.patch')
        self.assertNotIn(calls[-37], generic)
        self.assertEqual(calls[-36].name,
                         '0160-a22x-calls-Show-HD-while-wideband-sound-goes-both-ways.patch')
        self.assertNotIn(calls[-36], generic)
        self.assertEqual(calls[-35].name,
                         '0161-a22x-call-ui-Choose-between-several-Bluetooth-headsets.patch')
        self.assertNotIn(calls[-35], generic)
        self.assertEqual(calls[-34].name,
                         '0162-a22x-calls-Tones-for-the-start-the-end-and-a-hold-of-a-ca.patch')
        self.assertNotIn(calls[-34], generic)
        self.assertEqual(calls[-33].name,
                         '0163-a22x-calls-Vibration-patterns-a-rising-ring-the-headset-r.patch')
        self.assertNotIn(calls[-33], generic)
        self.assertEqual(calls[-32].name,
                         '0165-a22x-mm-recognise-the-lines-of-the-A22x-service.patch')
        self.assertNotIn(calls[-32], generic)
        self.assertEqual(calls[-31].name,
                         '0164-a22x-calls-Ring-in-the-ordinary-way-when-the-rising-sound.patch')
        self.assertNotIn(calls[-31], generic)
        self.assertEqual(calls[-30].name,
                         '0166-a22x-mm-Take-the-country-of-a-SIM-from-its-home-operator.patch')
        self.assertNotIn(calls[-30], generic)
        self.assertEqual(calls[-29].name,
                         '0167-a22x-contacts-Tell-the-service-which-numbers-the-address-.patch')
        self.assertNotIn(calls[-29], generic)
        self.assertEqual(calls[-28].name,
                         '0168-a22x-mm-Decline-a-caller-whom-a-rule-refuses-and-say-why-.patch')
        self.assertNotIn(calls[-28], generic)
        self.assertEqual(calls[-27].name,
                         '0169-a22x-notifier-Tell-about-a-blocked-call-only-if-the-user-.patch')
        self.assertNotIn(calls[-27], generic)
        self.assertEqual(calls[-26].name,
                         '0170-a22x-calls-say-when-a-call-goes-over-Wi-Fi.patch')
        self.assertNotIn(calls[-26], generic)
        self.assertEqual(calls[-25].name,
                         '0171-a22x-call-selector-let-a-long-name-not-widen-the-window.patch')
        self.assertNotIn(calls[-25], generic)
        self.assertEqual(calls[-24].name,
                         '0172-a22x-calls-join-two-calls-to-a-conference-and-show-its-me.patch')
        self.assertNotIn(calls[-24], generic)
        self.assertEqual(calls[-23].name,
                         '0173-a22x-call-ui-let-the-lock-screen-hold-resume-and-swap-cal.patch')
        self.assertNotIn(calls[-23], generic)
        self.assertEqual(calls[-22].name,
                         '0174-a22x-mm-never-hold-or-join-an-emergency-call.patch')
        self.assertNotIn(calls[-22], generic)
        self.assertEqual(calls[-21].name,
                         '0175-a22x-mm-await-the-answer-to-a-request-to-hold-a-call.patch')
        self.assertNotIn(calls[-21], generic)
        self.assertEqual(calls[-20].name,
                         '0178-a22x-calls-Keep-the-tones-at-the-end-and-during-a-hold-off.patch')
        self.assertNotIn(calls[-20], generic)
        self.assertEqual(calls[-19].name,
                         '0187-a22x-calls-Play-no-tones-while-the-voice-is-in-a-Bluetoot.patch')
        self.assertNotIn(calls[-19], generic)
        self.assertEqual(calls[-18].name,
                         '0188-a22x-calls-Load-the-sound-framework-only-when-it-is-neede.patch')
        self.assertNotIn(calls[-18], generic)
        self.assertEqual(calls[-17].name,
                         '0190-a22x-calls-Choose-the-ring-only-while-there-is-no-call.patch')
        self.assertNotIn(calls[-17], generic)
        self.assertEqual(calls[-16].name,
                         '0191-a22x-new-call-box-call-with-the-only-line-without-a-quest.patch')
        self.assertNotIn(calls[-16], generic)
        self.assertEqual(calls[-15].name,
                         '0192-a22x-calls-warn-of-a-poor-wi-fi-in-a-call.patch')
        self.assertNotIn(calls[-15], generic)
        self.assertEqual(calls[-14].name,
                         '0193-a22x-calls-say-that-airplane-mode-is-on-when-no-line-can-.patch')
        self.assertNotIn(calls[-14], generic)
        self.assertEqual(calls[-13].name,
                         '0194-a22x-mm-let-an-emergency-call-reach-the-service-without-a.patch')
        self.assertNotIn(calls[-13], generic)
        self.assertEqual(calls[-12].name,
                         '0195-a22x-calls-ask-the-next-line-when-one-cannot-make-an-emer.patch')
        self.assertNotIn(calls[-12], generic)
        self.assertEqual(calls[-11].name,
                         '0196-a22x-calls-keep-the-default-lines-with-their-cards.patch')
        self.assertNotIn(calls[-11], generic)
        self.assertEqual(calls[-10].name,
                         '0197-a22x-calls-ring-again-after-a-call-has-waited.patch')
        self.assertNotIn(calls[-10], generic)
        self.assertEqual(calls[-9].name,
                         '0198-a22x-calls-let-chosen-callers-ring-in-Do-not-disturb.patch')
        self.assertNotIn(calls[-9], generic)
        self.assertEqual(calls[-8].name,
                         '0199-a22x-calls-keep-the-name-colour-and-ring-of-a-SIM-with-it.patch')
        self.assertNotIn(calls[-8], generic)
        self.assertEqual(calls[-7].name,
                         '0200-a22x-calls-say-that-the-modem-has-stopped.patch')
        self.assertNotIn(calls[-7], generic)
        self.assertEqual(calls[-6].name,
                         '0201-a22x-calls-never-ask-for-a-line-in-an-emergency.patch')
        self.assertNotIn(calls[-6], generic)
        self.assertEqual(calls[-5].name,
                         '0202-a22x-calls-let-a-phone-without-a-usable-SIM-call-for.patch')
        self.assertNotIn(calls[-5], generic)
        self.assertEqual(calls[-4].name,
                         '0203-a22x-calls-ask-the-SIM-with-a-network-first-in-an-em.patch')
        self.assertNotIn(calls[-4], generic)
        self.assertEqual(calls[-3].name,
                         '0204-a22x-calls-take-a-call-for-help-also-before-there-is-a-l.patch')
        self.assertNotIn(calls[-3], generic)
        self.assertEqual(calls[-2].name,
                         '0205-a22x-calls-say-what-airplane-mode-leaves.patch')
        self.assertNotIn(calls[-2], generic)
        self.assertEqual(calls[-1].name,
                         '0206-a22x-calls-wait-until-the-line-has-been-read.patch')
        self.assertNotIn(calls[-1], generic)
        self.assertEqual(chatty[-34].name,
                         '0027-contacts-keep-the-draft-when-the-editor-is-unavailable.patch')
        self.assertEqual(chatty[-33].name,
                         '0029-mm-align-line-authority-header-with-calls.patch')
        self.assertEqual(chatty[-32].name,
                         '0028-mm-screen-incoming-sms-notifications.patch')
        self.assertEqual(chatty[-31].name,
                         '0030-mm-mark-class-0-flash-sms.patch')
        self.assertEqual(chatty[-30].name,
                         '0041-utils-keep-link-search-inside-the-text.patch')
        self.assertEqual(chatty[-29].name,
                         '0042-utils-handle-invalid-escapes-in-phone-numbers.patch')
        self.assertEqual(chatty[-28].name,
                         '0043-mm-Show-an-SMS-with-an-unknown-submission-result-as-.patch')
        self.assertEqual(chatty[-27].name,
                         '0044-mm-Read-a-national-sender-number-as-one-of-the-recei.patch')
        self.assertEqual(chatty[-26].name,
                         '0045-mm-Show-a-binary-SMS-as-a-data-message-not-as-the-se.patch')
        self.assertEqual(chatty[-25].name,
                         '0046-mm-Mute-a-conversation-without-marking-it-read.patch')
        self.assertEqual(chatty[-24].name,
                         '0047-ui-Tell-a-reader-of-older-messages-that-new-ones-arr.patch')
        self.assertEqual(chatty[-23].name,
                         '0048-tests-Wait-for-the-deletion-of-an-SMS-instead-of-a-f.patch')
        self.assertEqual(chatty[-22].name,
                         '0049-mm-Give-a-conversation-its-own-notification-sound.patch')
        self.assertEqual(chatty[-21].name,
                         '0049z-tests-let-the-page-test-run-on-a-slow-processor.patch')
        self.assertEqual(chatty[-20].name,
                         '0050-ui-Keep-a-conversation-at-its-end-while-it-is-laid-o.patch')
        self.assertEqual(chatty[-19].name,
                         '0051-history-Do-not-wait-for-a-database-that-was-closed.patch')
        self.assertEqual(chatty[-18].name,
                         '0052-mm-Let-a-replacing-SMS-take-the-place-of-the-earlier.patch')
        self.assertEqual(chatty[-17].name,
                         '0053-tests-Keep-every-mobile-status-row-within-360-px.patch')
        self.assertEqual(chatty[-16].name,
                         '0054-mm-Keep-the-unconfirmed-status-of-an-SMS-in-the-open.patch')
        self.assertEqual(chatty[-15].name,
                         '0055-history-Release-the-read-marker-before-replacing-a-m.patch')
        self.assertEqual(chatty[-14].name,
                         '0056-mm-Take-a-finished-message-off-the-queue-before-repo.patch')
        self.assertEqual(chatty[-13].name,
                         '0057-mm-Send-an-SMS-later-once.patch')
        self.assertEqual(chatty[-12].name,
                         '0058-mm-Keep-deleted-conversations-in-a-trash-for-30-days.patch')
        self.assertEqual(chatty[-11].name,
                         '0059-ui-Find-text-and-dates-in-a-conversation.patch')
        self.assertEqual(chatty[-10].name,
                         '0060-ui-Search-all-messages-by-sender-and-text.patch')
        self.assertEqual(chatty[-9].name,
                         '0061-ui-Forward-share-or-be-reminded-of-a-message.patch')
        self.assertEqual(chatty[-8].name,
                         '0062-ui-Zoom-a-long-message-and-copy-a-part-of-it.patch')
        self.assertEqual(chatty[-7].name,
                         '0063-css-Let-the-system-text-size-apply-to-messages.patch')
        self.assertEqual(chatty[-6].name,
                         '0064-mm-Wake-a-sleeping-phone-for-a-scheduled-SMS.patch')
        self.assertEqual(chatty[-5].name,
                         '0065-mm-recognise-the-lines-of-the-A22x-service-by-what-t.patch')
        self.assertEqual(chatty[-4].name,
                         '0066-mm-await-the-answer-when-a-stored-SMS-is-deleted.patch')
        self.assertEqual(chatty[-3].name,
                         '0067-mm-Take-the-country-of-a-SIM-from-its-home-operator.patch')
        self.assertEqual(chatty[-2].name,
                         '0068-mm-Mark-a-filtered-SMS-and-tell-about-it-only-on-req.patch')
        self.assertEqual(chatty[-1].name,
                         '0069-mm-Send-with-the-only-line-without-a-question.patch')

    def test_generic_and_optional_series(self):
        for name in ('gnome-calls', 'phosh'):
            generic = list(bp.patch_files({'source': name}))
            adapted = list(bp.patch_files({'source': name, 'adapters': ['a22x']}))
            self.assertEqual(adapted[:len(generic)], generic)
            self.assertGreater(len(adapted), len(generic))
            self.assertTrue(all('a22x-' in p.name for p in adapted[len(generic):]))
            for path in generic:
                lines = [line for line in path.read_text().splitlines() if line.startswith('+')]
                self.assertNotRegex('\n'.join(lines), r'org\.a22x|Modem/\d+|SIM/\d+|"a22x"')
        for bad in (['other'], ['a22x', 'a22x'], ['../not-a-series']):
            with self.assertRaises(ValueError):
                list(bp.patch_files({'source': 'phosh', 'adapters': bad}))
        with self.assertRaises(ValueError):
            list(bp.patch_files({'source': 'chatty', 'adapters': ['a22x']}))

    def test_no_host_build(self):
        with patch.dict(bp.os.environ, {}, clear=True), self.assertRaises(SystemExit):
            bp.main('debian-13', Path('/out/debian-13'))


if __name__ == '__main__':
    unittest.main()
