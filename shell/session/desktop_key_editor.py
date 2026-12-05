# SPDX-License-Identifier: MIT
"""A monitor's uncommitted shortcut profiles, edited by the native panel."""
import os
from pathlib import Path

import desktop_shortcuts as shortcuts
from desktop_native_bindings import NativeImporter, SKIPPED, apply_native, native_profile_path
from desktop_state import read_settings


DIAGNOSTIC_LABELS = {
    "conflict": "This definition wins over",
    "exec_on_activation": "Command runs on shortcut activation",
    "autostart_ignored": "Autostart skipped",
    "non_binding_ignored": "Other config directive skipped",
    "dynamic_include": "Dynamic include skipped",
    "include_missing": "Include did not resolve",
    "source_unreadable": "Cannot read source",
    "unsupported": "Unsupported binding",
}


class KeyEditor:
    PAGE = 6
    CHARS = 1024

    def __init__(self):
        self.saved = shortcuts.load_profiles()
        active, profiles = self.saved
        self.profiles = profiles.copy()
        self.name = active or next(iter(profiles), "Default")
        applied = read_settings(native_profile_path()).get("text")
        self.profiles[self.name] = applied if isinstance(applied, str) else profiles.get(self.name, shortcuts.default_text(True))
        self.catalog = shortcuts.catalog(True)
        self.page = self.text_page = 0
        self.diagnostics = []
        self.imported = None
        self.import_sources = []
        config = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")
        for dialect in ("i3", "sway"):
            source = config / dialect / "config"
            if source.is_file():
                self.import_sources.append((dialect, source))

    @property
    def text(self):
        return self.profiles[self.name]

    def set_text(self, value):
        if len(value.encode("utf-8")) > shortcuts.MAX_PROFILE_TEXT:
            raise ValueError("Shortcut profile exceeds the size limit")
        self.profiles[self.name] = value
        self.imported = None
        self.diagnostics = []

    def select(self, name):
        if name not in self.profiles:
            raise ValueError("Unknown keyboard profile")
        self.name = name
        self.page = self.text_page = 0
        self.imported = None
        self.diagnostics = []

    def document(self):
        rows = shortcuts.rows(self.text)
        pages = max(1, (len(rows) + self.PAGE - 1) // self.PAGE)
        text_pages = max(1, (len(self.text) + self.CHARS - 1) // self.CHARS)
        self.page = max(0, min(self.page, pages - 1))
        self.text_page = max(0, min(self.text_page, text_pages - 1))
        start = self.text_page * self.CHARS
        batch = []
        for row in rows[self.page * self.PAGE:(self.page + 1) * self.PAGE]:
            action = shortcuts.action_of(row.command, self.catalog)
            title = next((entry[1] for entry in self.catalog if entry[0] == action), row.command)
            batch.append(dict(line=row.line, key=shortcuts.display_chord(row.key), title=title[:160]))
        return dict(name=self.name, names=list(self.profiles), text=self.text[start:start + self.CHARS],
                    rows=batch, page=self.page, pages=pages, text_page=self.text_page, text_pages=text_pages,
                    actions=[dict(id=key, title=en) for key, en, _, _ in self.catalog],
                    can_import=bool(self.import_sources), preview_count=len(self.imported.final) if self.imported else 0,
                    diagnostics=[dict(location=d.display()[:240], label=DIAGNOSTIC_LABELS.get(d.code, d.code),
                                      detail=d.detail[:200]) for d in self.diagnostics[:40]])

    def change(self, control, request):
        command = request.get("command")
        value = request.get("value", "")
        if not isinstance(value, str):
            raise ValueError("Expected shortcut text")
        if command == "choose":
            self.select(value)
        elif command in ("new", "copy"):
            if len(self.profiles) >= shortcuts.MAX_PROFILES:
                raise ValueError("At most 32 keyboard profiles")
            if command == "new":
                name = shortcuts.new_name(self.profiles, "Profile")
                text = shortcuts.default_text(True)
            else:
                name = shortcuts.copy_name(self.profiles, self.name, "copy")
                text = self.text
            self.profiles[name] = text
            self.select(name)
        elif command == "delete":
            if len(self.profiles) <= 1:
                raise ValueError("Keep at least one keyboard profile")
            del self.profiles[self.name]
            self.select(next(iter(self.profiles)))
        elif command in ("next", "previous"):
            self.page += 1 if command == "next" else -1
        elif command in ("text-next", "text-previous"):
            self.text_page += 1 if command == "text-next" else -1
        elif command == "source":
            offset = self.text_page * self.CHARS
            self.set_text(self.text[:offset] + value + self.text[offset + self.CHARS:])
        elif command == "add":
            self.set_text(shortcuts.append_line(self.text, "bindsym Super+F12 mainline launcher"))
            self.page = max(0, (len(shortcuts.rows(self.text)) - 1) // self.PAGE)
        elif command in ("chord", "action", "remove"):
            row = next((row for row in shortcuts.rows(self.text) if row.line == request.get("line")), None)
            if row is None:
                raise ValueError("The selected shortcut changed")
            if command == "chord":
                chord = shortcuts.parse_chord(value)
                if not chord:
                    raise ValueError("Write a shortcut as Super+Space or Ctrl+Alt+T")
                line = row.render(key=chord)
            elif command == "action":
                action = next((entry[3] for entry in self.catalog if entry[0] == value), None)
                if not action:
                    raise ValueError("Unknown shortcut action")
                line = row.render(command=action)
            else:
                line = ""
            self.set_text(shortcuts.replace_line(self.text, row.line, line))
        elif command == "import":
            if not self.import_sources:
                raise ValueError("No i3 or Sway configuration was found")
            imported = NativeImporter().import_files(self.import_sources)
            if any(d.code == "source_unreadable" for d in imported.diagnostics):
                self.diagnostics = imported.diagnostics
                raise ValueError("Import incomplete. Check diagnostics")
            self.set_text(imported.render())
            self.imported = imported
            self.diagnostics = imported.diagnostics
            return "Import preview"
        elif command == "apply":
            imported = self.imported or NativeImporter().from_text(self.text)
            if self.imported is None and any(d.code not in SKIPPED for d in imported.diagnostics):
                self.diagnostics = imported.diagnostics
                raise ValueError("Review unsupported configuration lines before applying")
            if shortcuts.load_profiles() != self.saved:
                raise ValueError("Keyboard profiles changed. Reopen the editor before applying")
            apply_native(control, imported)
            shortcuts.save_profiles(self.name, self.profiles)
            self.saved = shortcuts.load_profiles()
            return "Shortcuts applied"
        else:
            raise ValueError("Unknown shortcut editor operation")
        return ""
