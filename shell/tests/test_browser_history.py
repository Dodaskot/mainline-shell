#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The Browser's most visited sites: counted from real loads only, private, and erasable."""
import json
import os
from pathlib import Path
import stat
import sys
import tempfile
import unittest

SHELL = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SHELL))
from browser_history import MAX_SITES, RECORD, TOP, TOP_SITES, History, origin


class BrowserHistory(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='mainline-browser-history-')
        self.profile = Path(self.temporary.name) / 'profile'
        self.profile.mkdir(mode=0o700)
        self.now = 1_800_000_000
        self.addCleanup(self.temporary.cleanup)

    def history(self):
        return History(self.profile, clock=lambda: self.now)

    def top(self):
        return json.loads((self.profile / TOP).read_text())['sites']

    def test_no_visit_means_no_list(self):
        history = self.history()
        self.assertEqual(history.top(), [])
        # Nothing is written, so the start page has no block to show.
        self.assertFalse((self.profile / TOP).exists())
        self.assertFalse((self.profile / RECORD).exists())

    def test_only_http_pages_are_sites(self):
        self.assertEqual(origin('https://Example.org/a?b#c'), 'https://example.org')
        self.assertEqual(origin('http://example.org:8080/'), 'http://example.org:8080')
        self.assertEqual(origin('https://example.org:443/x'), 'https://example.org')
        self.assertEqual(origin('https://user:pw@example.org/'), 'https://example.org')
        self.assertEqual(origin('https://[::1]:8443/x'), 'https://[::1]:8443')
        for address in ('about:blank', '', None, 'file:///etc/passwd', 'data:text/html,x', 'https://',
                        'https://example.org:99999/', 'javascript:alert(1)'):
            self.assertIsNone(origin(address), address)
        history = self.history()
        for address in ('about:blank', 'file:///etc/passwd', None):
            self.assertFalse(history.visit(address))
        self.assertEqual(history.top(), [])
        self.assertFalse((self.profile / TOP).exists())

    def test_most_visited_first(self):
        history = self.history()
        for address in ('https://news.example/a', 'https://news.example/b', 'https://news.example/c',
                        'https://wiki.example/x', 'https://wiki.example/y', 'https://once.example/'):
            self.now += 60
            self.assertTrue(history.visit(address))
        self.assertEqual(self.top(), [{'url': 'https://news.example/', 'visits': 3},
                                      {'url': 'https://wiki.example/', 'visits': 2},
                                      {'url': 'https://once.example/', 'visits': 1}])
        # Equal counts: the site opened last comes first.
        self.now += 60
        history.visit('https://once.example/again')
        self.assertEqual([row['url'] for row in self.top()][:3],
                         ['https://news.example/', 'https://once.example/', 'https://wiki.example/'])
        # Only origins and counts are stored: no page address, query or title.
        stored = (self.profile / RECORD).read_text() + (self.profile / TOP).read_text()
        for private in ('/a', '/again', 'x', 'y'):
            self.assertNotIn('example' + private, stored)

    def test_reload_is_one_visit(self):
        history = self.history()
        self.assertTrue(history.visit('https://news.example/a'))
        self.assertFalse(history.visit('https://news.example/a', previous='https://news.example/a'))
        self.assertFalse(history.visit('https://news.example/a#part', previous='https://news.example/a'))
        self.assertTrue(history.visit('https://news.example/b', previous='https://news.example/a'))
        self.assertEqual(self.top(), [{'url': 'https://news.example/', 'visits': 2}])

    def test_survives_restart_and_is_private(self):
        history = self.history()
        history.visit('https://news.example/a')
        history.visit('https://news.example/b')
        self.assertEqual(self.history().top(), [{'url': 'https://news.example/', 'visits': 2}])
        for name in (RECORD, TOP):
            self.assertEqual(stat.S_IMODE((self.profile / name).stat().st_mode) & 0o077, 0, name)

    def test_clear_erases_everything(self):
        history = self.history()
        history.visit('https://news.example/a')
        history.clear()
        self.assertEqual(history.top(), [])
        self.assertFalse((self.profile / TOP).exists())
        self.assertFalse((self.profile / RECORD).exists())
        self.assertEqual(self.history().top(), [])
        history.clear()  # twice is harmless

    def test_damaged_record_is_empty(self):
        for damaged in ('{', '[]', '{"sites":[]}', '{"sites":{"https://a.example":{"visits":"9","last":1}}}',
                        '{"sites":{"ftp://a.example":{"visits":3,"last":1}}}',
                        '{"sites":{"https://a.example/path":{"visits":3,"last":1}}}',
                        '{"sites":{"https://a.example":{"visits":-3,"last":1}}}'):
            (self.profile / RECORD).write_text(damaged)
            self.assertEqual(self.history().top(), [], damaged)

    def test_bounded(self):
        history = self.history()
        for index in range(MAX_SITES + 25):
            self.now += 1
            history.visit(f'https://site{index}.example/')
        history.visit('https://site0.example/second')
        self.assertLessEqual(len(history.sites), MAX_SITES)
        self.assertEqual(len(self.top()), TOP_SITES)
        self.assertLessEqual(len(self.history().sites), MAX_SITES)


if __name__ == '__main__':
    unittest.main()
