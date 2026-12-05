#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The Keyboard shortcuts panel's model: rows edited in place, chords, defaults and named profiles."""
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "shell"))
sys.path.insert(0, str(ROOT / "shell" / "session"))
from desktop_key_editor import KeyEditor
import desktop_shortcuts as shortcuts  # noqa: E402
from desktop_bindings import Importer  # noqa: E402
from desktop_native_bindings import NativeImporter, SKIPPED  # noqa: E402


class Shortcuts(unittest.TestCase):
    def test_defaults_compile_in_both_sessions(self):
        native = shortcuts.default_text(True, snap=True)
        imported = NativeImporter().from_text(native)
        self.assertEqual([item.code for item in imported.diagnostics if item.code not in SKIPPED], [])
        self.assertEqual(len(imported.final), len(shortcuts.DEFAULTS) + len(shortcuts.SNAP_DEFAULTS))
        self.assertNotIn("snap", shortcuts.default_text(True, snap=False))
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "keys.conf"
            source.write_text(shortcuts.default_text(False))
            sway = Importer().import_files((("sway", source),))
        self.assertEqual([item.code for item in sway.diagnostics if item.code not in SKIPPED], [])
        self.assertEqual(len(sway.final), len(shortcuts.DEFAULTS))

    def test_rows_keep_everything_else(self):
        text = ("# mine\nbindsym --release Mod4+x exec foo\nmode \"resize\" {\n    bindsym Left resize shrink width\n}\n"
                "bindcode 36 kill\nbindsym $mod+y kill\nbindsym Mod1+F4 kill\n")
        rows = shortcuts.rows(text)
        self.assertEqual([(row.line, row.flags, row.key, row.command) for row in rows],
                         [(1, ("--release",), "Mod4+x", "exec foo"), (7, (), "Mod1+F4", "kill")])
        actions = shortcuts.catalog(True)
        edited = shortcuts.replace_line(text, rows[1].line, rows[1].render(key="Ctrl+q",
                                                                          command="mainline overview"))
        self.assertEqual(edited.splitlines()[7], "bindsym Ctrl+q mainline overview")
        self.assertEqual(edited.splitlines()[:7], text.splitlines()[:7])
        self.assertEqual(shortcuts.action_of("mainline   overview", actions), "overview")
        self.assertIsNone(shortcuts.action_of("exec foo", actions))
        self.assertEqual(shortcuts.rows("bindsym Mod4+a \\\n kill\nbindsym Mod4+b kill\n"), [])

    def test_chords(self):
        self.assertEqual(shortcuts.display_chord("Mod4+space"), "Super+Space")
        self.assertEqual(shortcuts.display_chord("Super+Return"), "Super+Enter")
        self.assertEqual(shortcuts.display_chord("Mod4+Shift+q"), "Super+Shift+Q")
        self.assertEqual(shortcuts.display_chord("Super+comma"), "Super+,")
        for typed, spelled in (("Super+Space", "Super+space"), ("super + ,", "Super+comma"), ("Alt+F4", "Alt+F4"),
                               ("Ctrl+Shift+T", "Ctrl+Shift+t"), ("Super+Enter", "Super+Return"),
                               ("Super+←", "Super+Left"), ("Ctrl++", "Ctrl+plus")):
            self.assertEqual(shortcuts.parse_chord(typed), spelled, typed)
        for typed in ("", "Super+Super+a", "Hyper+a", "Super+Á", "Super+a b c'"):
            self.assertIsNone(shortcuts.parse_chord(typed), typed)
        # Whatever the panel writes back reads as the same chord.
        for typed in ("Super+Space", "Alt+F4", "Super+,", "Super+Shift+Q"):
            self.assertEqual(shortcuts.display_chord(shortcuts.parse_chord(typed)), typed)

    def test_native_edits_are_drafts_until_apply(self):
        with tempfile.TemporaryDirectory() as folder, patch.dict(os.environ, {"XDG_CONFIG_HOME": folder}):
            editor = KeyEditor()
            output = editor.document()
            row = output["rows"][0]
            original = editor.text
            editor.change(None, {"command": "copy"})
            editor.change(None, {"command": "chord", "line": row["line"], "value": "Alt+F9"})
            editor.change(None, {"command": "action", "line": row["line"], "value": "overview"})
            self.assertIn("bindsym Alt+F9 mainline overview", editor.text)
            self.assertEqual(editor.profiles["Default"], original)
            self.assertFalse(shortcuts.store_path().exists())
            with patch("desktop_key_editor.apply_native") as apply:
                editor.change(None, {"command": "apply"})
                apply.assert_called_once()
            name, profiles = shortcuts.load_profiles()
            self.assertEqual(name, editor.name)
            self.assertEqual(profiles["Default"], original)

    def test_native_source_pages_preserve_large_profiles(self):
        with tempfile.TemporaryDirectory() as folder, patch.dict(os.environ, {"XDG_CONFIG_HOME": folder}):
            editor = KeyEditor()
            large = "# тест\n" * 2000
            editor.set_text(large)
            editor.change(None, {"command": "text-next"})
            page = editor.document()
            self.assertGreater(page["text_pages"], 1)
            self.assertEqual(page["text"], large[editor.CHARS:2 * editor.CHARS])
            editor.change(None, {"command": "source", "value": "# changed\n"})
            self.assertEqual(editor.text, large[:editor.CHARS] + "# changed\n" + large[2 * editor.CHARS:])
            long_name = "a" * 64
            first = shortcuts.copy_name({}, long_name, "copy")
            self.assertNotEqual(first, shortcuts.copy_name({first: ""}, long_name, "copy"))

    def test_named_profiles(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "profiles.json"
            self.assertEqual(shortcuts.load_profiles(path), (None, {}))
            profiles = {"Default": "bindsym Mod4+a kill\n", "Work": ""}
            shortcuts.save_profiles("Work", profiles, path)
            self.assertEqual(shortcuts.load_profiles(path), ("Work", profiles))
            path.write_text('{"active": "Gone", "profiles": {"ok": "x", "\\u0001bad": "y", "n": 3}}')
            self.assertEqual(shortcuts.load_profiles(path), (None, {"ok": "x"}))
            with self.assertRaises(ValueError):
                shortcuts.save_profiles("a", {str(n): "" for n in range(shortcuts.MAX_PROFILES + 1)}, path)
        self.assertEqual(shortcuts.new_name({"Profile 2": ""}, "Profile"), "Profile 3")
        self.assertEqual(shortcuts.copy_name({"Default (copy)": ""}, "Default", "copy"), "Default (copy 2)")


if __name__ == "__main__":
    os.environ.setdefault("XDG_CONFIG_HOME", tempfile.mkdtemp(prefix="shortcuts-test-"))
    unittest.main()
