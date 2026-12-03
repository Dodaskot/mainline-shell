# SPDX-License-Identifier: MIT
"""Monitor-local desktop update dialog."""

from desktop_quick_details import detail_action, detail_tile
from desktop_widgets import Gtk, Pango, icon, label, mark


STATUSES = {
    "check": ("Checking for updates…", "Перевіряємо оновлення…", "Updates werden gesucht…"),
    "install": ("Installing the update…", "Встановлюємо оновлення…", "Das Update wird installiert…"),
    "available": ("An update is available.", "Доступне оновлення.", "Ein Update ist verfügbar."),
    "current": ("Mainline Shell is up to date.", "Mainline Shell оновлено.", "Mainline Shell ist auf dem neuesten Stand."),
    "pending": ("Update installed. Sign out and sign back in to use the new version.",
                "Оновлення встановлено. Вийдіть із сеансу й увійдіть знову, щоб запустити нову версію.",
                "Update installiert. Melden Sie sich ab und wieder an, um die neue Version zu verwenden."),
    "unconfigured": ("No update source is configured.", "Джерело оновлень не налаштовано.",
                     "Es ist keine Update-Quelle eingerichtet."),
    "error": ("The update operation failed.", "Не вдалося виконати оновлення.",
              "Der Update-Vorgang ist fehlgeschlagen."),
}
FIELDS = {
    "running": ("Running version", "Запущена версія", "Aktive Version"),
    "installed": ("Installed version", "Встановлена версія", "Installierte Version"),
    "latest": ("Latest version", "Доступна версія", "Neueste Version"),
    "source": ("Source", "Джерело", "Quelle"),
}


class UpdateView:
    def __init__(self, bar):
        self.bar = bar
        self.tr = bar.tr
        title = self.tr("Mainline Shell updates", "Оновлення Mainline Shell", "Mainline-Shell-Updates")
        bar.popup.get_accessible().set_name(title)
        body = mark(bar.popup_body, "ml-detail")
        heading = mark(bar.heading(title), "ml-detail-heading")
        glyph = mark(icon("refresh", 22), "ml-chrome-glyph")
        heading.pack_start(glyph, False, False, 0)
        heading.reorder_child(glyph, 0)
        self.close = mark(heading.get_children()[-1], "ml-detail-control")

        status_row = detail_tile(Gtk.Box(spacing=8), "sky")
        self.spinner = Gtk.Spinner(valign=Gtk.Align.CENTER, no_show_all=True)
        self.status = mark(label(wrap=True, xalign=0, max_width_chars=42), "ml-detail-title")
        status_row.pack_start(self.spinner, False, False, 0)
        status_row.pack_start(self.status, True, True, 0)
        body.pack_start(status_row, False, False, 0)

        self.versions = detail_tile(Gtk.Grid(column_spacing=12, row_spacing=6, no_show_all=True), "lavender")
        self.fields = {}
        for row, (key, translation) in enumerate(FIELDS.items()):
            name = mark(label(self.tr(*translation), xalign=0, valign=Gtk.Align.START), "ml-muted")
            value = label(wrap=True, wrap_mode=Pango.WrapMode.WORD_CHAR, max_width_chars=24, xalign=0,
                          selectable=True, hexpand=True)
            for column, widget in enumerate((name, value)):
                widget.set_no_show_all(True)
                self.versions.attach(widget, column, row, 1, 1)
            self.fields[key] = name, value
        body.pack_start(self.versions, False, False, 0)

        self.error = mark(label(wrap=True, wrap_mode=Pango.WrapMode.WORD_CHAR, max_width_chars=42,
                                selectable=True, xalign=0, no_show_all=True), "ml-muted")
        body.pack_start(self.error, False, False, 0)
        actions = Gtk.Box(spacing=8, halign=Gtk.Align.END)
        self.check = detail_action(self.tr("Check again", "Перевірити ще раз", "Erneut prüfen"),
                                   bar.desktop.start_update, "refresh")
        self.install = detail_tile(detail_action(self.tr("Install update", "Встановити оновлення", "Update installieren"),
                                                 lambda: bar.desktop.start_update("install")), "mint")
        self.install.set_no_show_all(True)
        actions.add(self.check)
        actions.add(self.install)
        body.pack_start(actions, False, False, 0)
        self.resize()

    def resize(self):
        width = min(404, self.bar.output["rect"]["width"] - 16)
        self.bar.popup_body.set_size_request(max(1, width), -1)
        if self.bar.popup.get_mapped():
            self.bar.popup.resize(1, 1)

    def refresh(self, result, busy, error):
        state = busy or ("error" if error else result.get("state", "check"))
        self.status.set_text(self.tr(*STATUSES[state]))
        self.spinner.set_visible(bool(busy))
        if busy:
            self.spinner.start()
        else:
            self.spinner.stop()
        for key, (name, value) in self.fields.items():
            text = result.get(key, "")
            value.set_text(text)
            name.set_visible(bool(text))
            value.set_visible(bool(text))
        self.versions.set_visible(any(result.get(key) for key in FIELDS))
        self.error.set_text(error)
        self.error.set_visible(bool(error))
        self.check.set_sensitive(not busy)
        self.install.set_sensitive(not busy)
        self.install.set_visible(result.get("state") == "available" and bool(result.get("latest")))
        self.resize()
