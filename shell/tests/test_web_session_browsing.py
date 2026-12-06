#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The Chromium session's protocol without an engine or a network (ported from the Recovery's
tests/test_web_session_browsing.py): visibility and sizes reach the compositor, a page's new window
becomes a card only when the renderer says so, paste goes only to the field it was asked for, the
start page's visits are counted, downloads are published, and addresses, tabs and flags keep the
Recovery's rules."""
from collections import deque
import io
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

SHELL = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SHELL))
import web_session  # noqa: E402
from browser_downloads import Downloads  # noqa: E402
from browser_history import History  # noqa: E402


class Session(unittest.TestCase):
    """serve() against a scripted engine: STEPS are renderer packets (bytes), engine events (dicts) or None,
    which lets the engine answer what it was asked."""

    def exercise(self, steps, results=None, history=None, downloads=None, mobile=False):
        ui, compositor = Mock(), Mock()
        reader, writer = 13, 14
        inputs, reads, replies, commands = deque(), deque(), deque(), []
        answers = {
            'Browser.getVersion': {'product': 'Chrome/158.0.8127.107'},
            'Target.getTargets': {'targetInfos': [{'type': 'page', 'targetId': 'page'}]},
            'Target.attachToTarget': {'sessionId': 'tab'},
            'Target.activateTarget': {},
            'Target.createTarget': {'targetId': 'created'},
            'Target.getTargetInfo': {'targetInfo': {'targetId': 'page', 'title': 'Fixture'}},
            'Runtime.evaluate': {'result': {'value': False}},
            'Page.createIsolatedWorld': {'executionContextId': 7},
            'Page.getNavigationHistory': {'currentIndex': 0, 'entries': [{'id': 1, 'url': 'http://127.0.0.1/'}]},
            'Page.getFrameTree': {'frameTree': {'frame': {'id': 'main', 'url': 'http://127.0.0.1:8000/page'}}},
        }
        answers.update(results or {})

        def encoded(message):
            return json.dumps(message).encode() + b'\0'

        def write(fd, data):
            self.assertEqual(fd, writer)
            command = json.loads(bytes(data)[:-1])
            commands.append((command['method'], command['params'], command.get('sessionId')))
            if command['method'] in answers:
                replies.append(encoded({'id': command['id'], 'result': answers[command['method']]}))
            return len(data)

        def select_ready(*_args):
            while steps and steps[0] is None and not replies:
                steps.popleft()
            if not steps:
                inputs.append(b'Q')
                return [ui], [], []
            if steps[0] is None:
                reads.append(replies.popleft())
            else:
                item = steps.popleft()
                if isinstance(item, bytes):
                    inputs.append(item)
                    return [ui], [], []
                reads.append(encoded(item))
            return [reader], [], []

        ui.recv.side_effect = lambda *_: inputs.popleft()
        with (patch.object(web_session.os, 'write', side_effect=write),
              patch.object(web_session.os, 'read', side_effect=lambda *_: reads.popleft()),
              patch.object(web_session.select, 'select', side_effect=select_ready),
              patch.object(web_session, 'available_mib', return_value=4000)):
            web_session.serve(ui, compositor, reader, writer, mobile=mobile, history=history, downloads=downloads,
                              slot_pixels=3840 * 2160)
        ui_packets = [call.args[0] for call in ui.send.call_args_list]
        compositor_packets = [call.args[0] for call in compositor.send.call_args_list]
        return commands, ui_packets, compositor_packets

    def test_visibility_and_frame_acknowledgements_bypass_the_startup_queue(self):
        _, _, packets = self.exercise(deque([b'V0', b'V0', b'A0', b'V1', b'A1']))
        self.assertEqual(packets, [b'V0', b'A0', b'V1', b'A1'])

    def test_video_contexts_release_independently_and_hidden_targets_cannot_inhibit(self):
        def idle(context, active, session='tab'):
            return {'method': 'Runtime.bindingCalled', 'sessionId': session,
                    'params': {'name': 'mainlineVideoIdle', 'executionContextId': context, 'payload': active}}

        _, packets, _ = self.exercise(deque([
            b'I1 1 ', None,
            idle(7, '1'), idle(8, '1'), idle(7, '0'),
            idle(9, '1', 'background'), idle(8, '0'),
            idle(7, '1'), b'V0', idle(7, '1'), b'V1',
            idle(7, '1'), {'method': 'Runtime.executionContextsCleared', 'sessionId': 'tab'},
        ]))
        self.assertEqual([packet for packet in packets if packet.startswith(b'B')],
                         [b'B1', b'B1', b'B0', b'B1', b'B0', b'B1', b'B0'])

    def test_isolated_video_frames_only_inhibit_for_their_own_active_page(self):
        def attach(parent, child, kind='iframe'):
            return {'method': 'Target.attachedToTarget', 'sessionId': parent,
                    'params': {'sessionId': child, 'targetInfo': {'type': kind, 'targetId': child}}}

        def idle(frame, active):
            return {'method': 'Runtime.bindingCalled', 'sessionId': frame,
                    'params': {'name': 'mainlineVideoIdle', 'executionContextId': 7, 'payload': active}}

        commands, packets, _ = self.exercise(deque([
            b'I1 1 ', None,
            attach('unrelated', 'outside'), idle('outside', '1'),
            attach('tab', 'worker', 'worker'), idle('worker', '1'),
            attach('tab', 'child'), attach('child', 'nested'),
            idle('tab', '1'), idle('child', '1'), idle('tab', '0'),
            idle('nested', '1'),
            {'method': 'Runtime.executionContextsCleared', 'sessionId': 'child'},
            {'method': 'Target.detachedFromTarget', 'sessionId': 'tab', 'params': {'sessionId': 'child'}},
            idle('nested', '1'), idle('child', '1'),
        ]))
        self.assertEqual([packet for packet in packets if packet.startswith(b'B')],
                         [b'B1', b'B1', b'B1', b'B0'])
        auto_attached = {scope for method, params, scope in commands if method == 'Target.setAutoAttach'
                         and params['autoAttach'] and params['flatten'] and not params['waitForDebuggerOnStart']}
        self.assertEqual(auto_attached, {'tab', 'child', 'nested'})
        registrations = [params for method, params, scope in commands
                         if method == 'Runtime.addBinding' and scope == 'child']
        self.assertEqual(registrations, [{'name': 'mainlineVideoIdle', 'executionContextName': web_session.WORLD}])
        self.assertTrue(any(method == 'Page.addScriptToEvaluateOnNewDocument' and scope == 'nested'
                            and params['worldName'] == web_session.WORLD and params.get('runImmediately')
                            for method, params, scope in commands))

    def test_a_viewport_is_drawn_at_its_device_pixels(self):
        # 1.5x: 800 x 600 CSS pixels in a 1200 x 900 frame, the window at a fractional scale of 180/120.
        commands, _, packets = self.exercise(deque([b'v3 800 600 1200 900', b'v4 640 480 1280 960']))
        self.assertEqual(packets, [b'S1200 900 3 800 600 180', b'S1280 960 4 640 480 240'])
        # The PC's page is not emulated: the window itself has the CSS size.
        self.assertNotIn('Emulation.setDeviceMetricsOverride', [method for method, _, _ in commands])

    def test_invalid_viewports_are_refused(self):
        _, ui_packets, packets = self.exercise(deque([b'v0 800 600 1200 900', b'v1 800 600 99999 900',
                                                      b'v1 800 600 4000 3000', b'v1 8 8 9 9']))
        self.assertEqual(packets, [])
        self.assertEqual(ui_packets.count(b'SInvalid browser viewport'), 4)
        with self.assertRaises(ValueError):
            web_session.parse_viewport('1 800 600 3841 2160', 3840 * 2160)
        self.assertEqual(web_session.parse_viewport('9 800 600', 3840 * 2160), (9, 800, 600, 800, 600))

    def test_the_phone_emulates_its_screen_and_touch(self):
        commands, _, _ = self.exercise(deque([b'v1 360 640 720 1280', b'I1 1 ', None]), mobile=True)
        metrics = [params for method, params, _ in commands if method == 'Emulation.setDeviceMetricsOverride']
        self.assertTrue(metrics)
        self.assertEqual((metrics[-1]['width'], metrics[-1]['height'], metrics[-1]['deviceScaleFactor'],
                          metrics[-1]['mobile']), (360, 640, 2.0, True))
        self.assertIn('Emulation.setTouchEmulationEnabled', [method for method, _, _ in commands])
        agents = [params for method, params, _ in commands if method == 'Emulation.setUserAgentOverride']
        self.assertIn('Android', agents[-1]['userAgent'])

    def test_selection_is_acknowledged_and_the_title_is_asked(self):
        _, ui_packets, _ = self.exercise(deque([b'I5 1 ', None]))
        self.assertIn(b'I5', ui_packets)
        self.assertIn(b'WFixture', ui_packets)
        self.assertLess(ui_packets.index(b'I5'), ui_packets.index(b'WFixture'))

    def test_a_pages_new_window_becomes_a_card_only_when_the_renderer_says_so(self):
        opened = {'method': 'Target.targetCreated', 'params': {'targetInfo': {
            'type': 'page', 'targetId': 'child', 'openerId': 'page'}}}
        commands, ui_packets, _ = self.exercise(deque([b'I5 1 ', None, opened, b'q1', b'I6 2 ', None]))
        self.assertIn(b'Q5', ui_packets)
        self.assertIn(b'I6', ui_packets)
        attached = [params['targetId'] for method, params, _ in commands if method == 'Target.attachToTarget']
        self.assertEqual(attached, ['page', 'child'])
        self.assertNotIn('Target.createTarget', [method for method, _, _ in commands])
        refused, ui_packets, _ = self.exercise(deque([b'I5 1 ', None, opened, b'q0']))
        self.assertIn(('Target.closeTarget', {'targetId': 'child'}, None), refused)

    def test_paste_goes_through_the_sessions_world_as_arguments(self):
        commands, _, _ = self.exercise(deque([b'I1 1 ', None, b'k1', b'p7', None, 'P7 Київ "x"; alert(1)'.encode(), None,
                                              b'P7 again', b'P8 other']))
        calls = [params for method, params, _ in commands if method == 'Runtime.callFunctionOn']
        self.assertEqual([[argument['value'] for argument in call['arguments']] for call in calls],
                         [['7', False, ''], ['7', True, 'Київ "x"; alert(1)']])
        self.assertTrue(all(call['executionContextId'] == 7 and 'alert' not in call['functionDeclaration']
                            for call in calls))

    def test_no_paste_without_the_pages_focus(self):
        commands, _, _ = self.exercise(deque([b'I1 1 ', None, b'p7', b'P7 text']))
        self.assertNotIn('Runtime.callFunctionOn', [method for method, _, _ in commands])

    def test_a_finished_load_is_one_visit_of_its_site(self):
        with tempfile.TemporaryDirectory() as folder:
            history = History(Path(folder))
            loaded = {'method': 'Page.loadEventFired', 'sessionId': 'tab', 'params': {}}
            self.exercise(deque([b'I1 1 ', None, loaded, None, loaded, None]), history=history)
            top = json.loads((Path(folder) / 'top-sites.json').read_text())['sites']
            self.assertEqual(top, [{'url': 'http://127.0.0.1:8000/', 'visits': 1}])
            failed = {'Page.getFrameTree': {'frameTree': {'frame': {
                'id': 'main', 'url': 'chrome-error://chromewebdata/', 'unreachableUrl': 'http://other.test/'}}}}
            self.exercise(deque([b'I1 1 ', None, loaded, None]), results=failed, history=history)
            top = json.loads((Path(folder) / 'top-sites.json').read_text())['sites']
            self.assertEqual([site['url'] for site in top], ['http://127.0.0.1:8000/'])

    def test_clear_erases_cookies_cache_and_visits(self):
        with tempfile.TemporaryDirectory() as folder:
            history = History(Path(folder))
            history.visit('https://example.test/a')
            commands, ui_packets, _ = self.exercise(deque([b'I1 1 ', None, b'C']), history=history)
            methods = [method for method, _, _ in commands]
            self.assertIn('Storage.clearCookies', methods)
            self.assertIn('Network.clearBrowserCache', methods)
            self.assertFalse((Path(folder) / 'top-sites.json').exists())
            self.assertIn(b'SBrowsing data cleared', ui_packets)

    def test_downloads_are_staged_then_published_without_replacing(self):
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder) / 'Downloads'
            target.mkdir()
            (target / 'Report.bin').write_bytes(b'existing')
            sent = []
            downloads = Downloads(sent.append, target)
            begin = {'method': 'Browser.downloadWillBegin', 'params': {'guid': 'a1b2c3d4-0000', 'suggestedFilename': 'Report.bin'}}
            progress = {'method': 'Browser.downloadProgress', 'params': {'guid': 'a1b2c3d4-0000', 'state': 'inProgress',
                                                                         'receivedBytes': 5, 'totalBytes': 10}}
            done = {'method': 'Browser.downloadProgress', 'params': {'guid': 'a1b2c3d4-0000', 'state': 'completed'}}
            stage = Path(downloads.directory())
            (stage / 'a1b2c3d4-0000').write_bytes(b'payload')
            commands, _, _ = self.exercise(deque([begin, progress, done]), downloads=downloads)
            behavior = [params for method, params, _ in commands if method == 'Browser.setDownloadBehavior']
            self.assertEqual(behavior, [{'behavior': 'allowAndName', 'downloadPath': str(stage), 'eventsEnabled': True}])
            self.assertEqual(sent, ['P-', 'P50', 'P', 'YReport (1).bin', 'SDownloads'])
            self.assertEqual((target / 'Report (1).bin').read_bytes(), b'payload')
            self.assertEqual((target / 'Report.bin').read_bytes(), b'existing')
            downloads.close()
            self.assertEqual(sorted(path.name for path in target.iterdir()), ['Report (1).bin', 'Report.bin'])

    def test_a_canceled_download_leaves_nothing(self):
        with tempfile.TemporaryDirectory() as folder:
            sent = []
            downloads = Downloads(sent.append, folder)
            stage = Path(downloads.directory())
            downloads.begin('feedc0de-1', '../../escape.sh')
            (stage / 'feedc0de-1').write_bytes(b'partial')
            downloads.finish('feedc0de-1', False)
            downloads.begin('../../etc', 'bad')  # a GUID is never a path
            self.assertEqual(sent, ['P-', 'P', 'SDownload canceled'])
            downloads.close()
            self.assertEqual(os.listdir(folder), [])


class Errors(unittest.TestCase):
    def test_only_errors_reach_the_log_with_addresses_masked(self):
        read, write = os.pipe()
        lines = ['[1:1:x:ERROR:net/socket.cc:1] failed https://private.example/path?token=1',
                 '[1:1:x:ERROR:dbus/bus.cc:1] no bus', '[1:1:x:INFO:other.cc:1] not an error',
                 '[1:1:x:FATAL:gpu.cc:1] stopped']
        os.write(write, ('\n'.join(lines) + '\n').encode())
        os.close(write)
        out = io.StringIO()
        web_session.forward_errors(read, out=out).join(5)
        shown = out.getvalue().splitlines()
        self.assertEqual(len(shown), 2)
        self.assertIn('<address>', shown[0])
        self.assertNotIn('private.example', out.getvalue())
        self.assertIn(':FATAL:', shown[1])


class LiveTabs(unittest.TestCase):
    """Recovery #6 (2026-11-29): tabs stay live while memory allows, never more than LIVE_TABS."""

    def test_counts_and_memory(self):
        close = web_session.tabs_to_close
        plenty, short = 2000, web_session.LIVE_FREE_MIB - 1
        tabs = {n: ['t%d' % n] for n in range(1, 6)}
        self.assertEqual(close(tabs, 5, plenty), [])
        self.assertEqual(close(tabs, 5, short), [1])
        self.assertEqual(close(tabs, 5, None), [])
        self.assertEqual(close({1: ['a']}, 1, 50), [])
        self.assertEqual(close({1: ['a'], 2: ['b']}, 1, short), [2])
        full = {n: ['t%d' % n, 'p%d' % n] for n in range(web_session.LIVE_TABS + 2)}
        self.assertEqual(close(full, web_session.LIVE_TABS + 1, plenty), [0, 1])
        self.assertEqual(close(full, web_session.LIVE_TABS + 1, short), [0, 1, 2])
        self.assertEqual(close({1: ['a'], 2: ['b']}, 3, short), [1])

    def test_available_memory_is_read_from_meminfo(self):
        with tempfile.TemporaryDirectory() as folder:
            meminfo = Path(folder, 'meminfo')
            meminfo.write_text('MemTotal:        3836332 kB\nMemFree:          471072 kB\nMemAvailable:    1410976 kB\n')
            self.assertEqual(web_session.available_mib(str(meminfo)), 1377)
            meminfo.write_text('garbage\n')
            self.assertIsNone(web_session.available_mib(str(meminfo)))
            self.assertIsNone(web_session.available_mib(str(Path(folder, 'missing'))))


class Address(unittest.TestCase):
    def test_addresses_hosts_and_searches(self):
        cases = {
            'https://example.org/a?b=c': 'https://example.org/a?b=c',
            'example.org': 'https://example.org',
            'github.com/Dodaskot/mainline-shell': 'https://github.com/Dodaskot/mainline-shell',
            '  example.org  ': 'https://example.org',
            '192.168.1.1': 'https://192.168.1.1',
            'localhost:8080/x': 'https://localhost:8080/x',
            'http://127.0.0.1:8000/': 'http://127.0.0.1:8000/',
            'how to root a22x': 'https://www.google.com/search?q=how+to+root+a22x',
            'what is 2+2?': 'https://www.google.com/search?q=what+is+2%2B2%3F',
        }
        for typed, expected in cases.items():
            self.assertEqual(web_session.address(typed), expected, typed)

    def test_other_schemes_and_control_characters_are_refused(self):
        for typed in ('file:///etc/passwd', 'ftp://example.org', 'javascript:alert(1)', '', ' ', 'a\nb', 'x' * 2049,
                      'https://user:pass@example.org', 'https://example.org and more'):
            with self.assertRaises(ValueError, msg=typed):
                web_session.address(typed)


class EngineFlags(unittest.TestCase):
    def test_no_automation_mark_a_private_profile_and_the_compositors_pace(self):
        arguments = web_session.engine_arguments('/usr/lib/chromium/chromium', '/home/u/.local/share/mainline-shell/browser/chromium',
                                                 '/home/u/.cache/mainline-shell/browser', False, environ={})
        self.assertIn('--disable-blink-features=AutomationControlled', arguments)
        self.assertIn('--disk-cache-dir=/home/u/.cache/mainline-shell/browser', arguments)
        self.assertEqual(arguments[-1], '--user-data-dir=/home/u/.local/share/mainline-shell/browser/chromium')
        self.assertIn('--ozone-platform=wayland', arguments)
        self.assertIn('--force-device-scale-factor=1', arguments)
        self.assertNotIn('--disable-frame-rate-limit', arguments)
        self.assertNotIn('--disable-site-isolation-trials', arguments)


class PreReadyCommands(unittest.TestCase):
    def test_newest_selection_survives_a_saturated_queue(self):
        initial = [b'I1 1 ', b'Nhttps://example.org/a']
        initial.extend(b'T' + str(i).encode() for i in range(web_session.PENDING_COMMANDS - len(initial)))
        queue = deque()
        for packet in initial:
            web_session.queue_command(queue, packet)
        web_session.queue_command(queue, b'I2 2 https://example.org/b')
        web_session.queue_command(queue, b'Tqueue full')
        for sequence in range(3, 300):
            latest = f'I{sequence} 3 https://example.org/c'.encode()
            web_session.queue_command(queue, latest)
        self.assertEqual(list(queue), initial + [latest])

    def test_selections_keep_order_with_navigation_and_closing_below_capacity(self):
        commands = [b'I1 1 ', b'I2 2 ', b'Nhttps://example.org/b', b'O1', b'I3 3 ', b'I4 4 ']
        queue = deque()
        for packet in commands:
            web_session.queue_command(queue, packet)
        self.assertEqual(list(queue), commands)


if __name__ == '__main__':
    unittest.main()
