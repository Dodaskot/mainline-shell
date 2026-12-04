#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Monitor-local network, Bluetooth and playback panels."""
from gi.repository import GLib

from desktop_widgets import Gdk, Gtk, Pango, button, icon, label, mark, replace_contents


DETAILS = {"wifi": ("Wi-Fi", "Wi-Fi"), "bluetooth": ("Bluetooth", "Bluetooth"),
           "audio": ("Audio", "Звук")}
STATUS_DETAILS = {"wifi": "wifi", "bluetooth": "bluetooth", "volume": "audio"}
DETAIL_GLYPHS = {"wifi": "wifi", "bluetooth": "bluetooth", "audio": "speaker"}
CONTROL = 40


def detail_tile(widget, tone):
    return mark(widget, "ml-chrome-tile", "ml-detail-tile", "ml-" + tone)


def detail_action(text, activate, symbol=None, *, show_label=True):
    return mark(button(text, activate, symbol, show_label=show_label), "ml-detail-control")


class QuickDetails:
    def __init__(self, bar, kind, standalone=False):
        self.bar = bar
        self.kind = kind
        self.tr = bar.tr
        self.previous = None
        self.inflight = 0
        self.dragging = False
        self.slider_timers = {}
        self.resize_idle = 0
        self.closed = False
        self.items = {}
        self.network_cards = {}
        self.network_names = {}
        self.prompt_target = None
        self.password_entry = None
        self.password_reveal = None
        self.device_filter = ""
        self.device_rows = []
        self.no_matching_devices = None
        mark(bar.popup_body, "ml-detail")
        # Opened on its own (Settings' Sound mixer), the panel has no way back to Quick settings.
        back = None if standalone else detail_action(self.tr("Quick settings", "Швидкі налаштування"),
                                                     lambda: bar.open("quick"), "go-previous-symbolic",
                                                     show_label=False)
        heading = bar.heading(self.tr(*DETAILS[kind]), back)
        mark(heading, "ml-detail-heading")
        if back:
            heading.reorder_child(back, 0)
        glyph = mark(icon(DETAIL_GLYPHS[kind], 22), "ml-chrome-glyph")
        heading.pack_start(glyph, False, False, 0)
        heading.reorder_child(glyph, 1 if back else 0)
        mark(heading.get_children()[-1], "ml-detail-control")
        for control in (back, heading.get_children()[-1]):
            if control:
                control.set_valign(Gtk.Align.CENTER)
        self.body = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8, margin_start=2,
                            margin_end=2, margin_bottom=4)
        self.scroller = mark(Gtk.ScrolledWindow(hscrollbar_policy=Gtk.PolicyType.NEVER,
                                                vscrollbar_policy=Gtk.PolicyType.AUTOMATIC,
                                                propagate_natural_height=True), "ml-scroll")
        self.scroller.add(self.body)
        bar.popup_body.pack_start(self.scroller, False, False, 0)
        self.prompt = mark(detail_tile(Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6), "lavender"),
                           "ml-detail-password")
        self.prompt.set_no_show_all(True)
        self.error = mark(label(wrap=True, xalign=0, max_width_chars=32), "ml-muted")
        self.error.set_no_show_all(True)
        bar.popup_body.pack_start(self.error, False, False, 0)
        self.resize()
        self.refresh(bar.desktop.device)

    def panel_width(self):
        return max(1, min(408, self.bar.output["rect"]["width"] - 16))

    def resize(self):
        rect = self.bar.output["rect"]
        width = self.panel_width()
        natural = self.body.get_preferred_height_for_width(max(1, width - 34))[1]
        limit = max(24, min(425, rect["height"] - self.bar.top_reserve() - 130))
        self.bar.popup_body.set_size_request(width, -1)
        self.scroller.set_min_content_height(-1)
        self.scroller.set_max_content_height(limit)
        self.scroller.set_min_content_height(max(1, min(natural, limit)))
        if not self.resize_idle:
            self.resize_idle = GLib.idle_add(self.resize_window)

    def resize_window(self):
        self.resize_idle = 0
        if not self.closed and self.bar.popup is not None:
            size = self.bar.popup_body.get_preferred_size()[1]
            self.bar.popup.resize(max(1, size.width), max(1, size.height))
        return GLib.SOURCE_REMOVE

    def close(self):
        self.closed = True
        if self.resize_idle:
            GLib.source_remove(self.resize_idle)
            self.resize_idle = 0
        for timer, words in self.slider_timers.values():
            GLib.source_remove(timer)
            if self.bar.desktop.live:
                self.bar.desktop.change_control(words, lambda _: None)
        self.slider_timers.clear()
        self.clear_prompt()

    def error_text(self, text):
        if not self.closed:
            self.error.set_text(text)
            self.error.set_visible(bool(text))
            self.resize()

    def send(self, words):
        self.error_text("")
        self.inflight += 1

        def finish():
            self.inflight -= 1

        def failed(message):
            self.previous = None
            self.error_text(message)

        self.bar.desktop.change_control(words, failed, finish)

    def refresh(self, device):
        if self.closed or self.dragging or self.slider_timers or self.inflight:
            return
        status = device.get("sound" if self.kind == "audio" else self.kind)
        details = device.get("radio_page") or {}
        if details.get("page") != self.kind:
            details = None
        model = (status, details)
        if self.previous == model:
            return
        self.previous = model
        focused = self.bar.popup.get_focus()
        identity = next((key for key, widget in self.items.items() if widget is focused), None)
        password_focused = focused is not None and focused is self.password_entry
        filter_cursor = focused.get_position() if identity == "device-filter" else None
        position = self.scroller.get_vadjustment().get_value()
        self.items.clear()
        self.network_cards.clear()
        self.network_names.clear()
        self.device_rows.clear()
        self.no_matching_devices = None
        if parent := self.prompt.get_parent():
            parent.remove(self.prompt)
        replace_contents(self.body)
        if details is None:
            self.note(self.tr("Loading…", "Завантаження…"))
        elif details.get("unavailable"):
            self.note(self.tr("Could not read the current settings", "Не вдалося прочитати поточні налаштування"))
        else:
            {"wifi": self.wifi, "bluetooth": self.bluetooth, "audio": self.audio}[self.kind](status, details)
        if self.prompt_target in self.network_cards:
            self.network_cards[self.prompt_target].pack_start(self.prompt, False, False, 0)
            self.items["password-reveal"] = self.password_reveal
            self.update_network_prompt_toggle(self.prompt_target)
        elif self.prompt_target is not None:
            self.clear_prompt()
        self.body.show_all()
        if self.no_matching_devices is not None:
            self.filter_devices()
        if identity in self.items:
            self.items[identity].grab_focus()
            if filter_cursor is not None:
                self.items[identity].set_position(filter_cursor)
        if password_focused and self.prompt_target is not None:
            focused.grab_focus()
        if position:
            GLib.idle_add(self.restore_scroll, position)
        self.resize()

    def restore_scroll(self, value):
        if not self.closed:
            self.scroller.get_vadjustment().set_value(value)
        return GLib.SOURCE_REMOVE

    def note(self, text, container=None):
        widget = mark(label(text, wrap=True, xalign=0, max_width_chars=34), "ml-muted")
        (self.body if container is None else container).pack_start(widget, False, False, 0)
        return widget

    def radio(self, title, enabled, sensitive, service, suffix, scan, scanning=False, *, filter_entry=None):
        group = Gtk.Box(spacing=8)
        row = detail_tile(Gtk.Box(spacing=8), "sky" if service == "wifi" else "mint")
        row.pack_start(mark(icon(service, 22), "ml-chrome-glyph"), False, False, 0)
        if filter_entry is None:
            row.pack_start(label(title, xalign=0, ellipsize=Pango.EllipsizeMode.END), True, True, 0)
        switch = Gtk.Switch(active=enabled, sensitive=sensitive, valign=Gtk.Align.CENTER)
        switch.get_accessible().set_name(title)

        def change(_switch, on):
            self.send([service, "on" if on else "off", *suffix])
            return True

        switch.connect("state-set", change)
        self.items["radio"] = switch
        row.pack_end(switch, False, False, 0)
        text = self.tr("Stop", "Зупинити") if scanning else self.tr("Scan", "Сканувати")
        scan_button = mark(detail_action(text, lambda: self.send(scan), "refresh"),
                           "ml-chrome-tile", "ml-apricot" if service == "wifi" else "ml-lavender")
        scan_button.set_sensitive(enabled and sensitive and bool(scan))
        self.items["search"] = scan_button
        group.pack_start(row, filter_entry is None, filter_entry is None, 0)
        if filter_entry is not None:
            group.pack_start(filter_entry, True, True, 0)
        group.pack_end(scan_button, False, False, 0)
        self.body.add(group)

    def row(self, identity, name, subtitle, symbol, action_name, action, tone, enabled=True, *, secure=False):
        tile = detail_tile(Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6), tone)
        row = mark(Gtk.Box(spacing=8), "ml-detail-item")
        row.pack_start(mark(icon(symbol, 22), "ml-chrome-glyph"), False, False, 2)
        if secure:
            row.pack_start(mark(icon("lock", 17), "ml-chrome-glyph"), False, False, 0)
        labels = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, valign=Gtk.Align.CENTER)
        labels.add(mark(label(name, xalign=0, ellipsize=Pango.EllipsizeMode.END, max_width_chars=21), "ml-detail-title"))
        labels.add(mark(label(subtitle, xalign=0, ellipsize=Pango.EllipsizeMode.END, max_width_chars=21), "ml-muted"))
        row.pack_start(labels, True, True, 0)
        select = mark(detail_action(action_name, action), "ml-detail-state-action", "ml-" + tone)
        select.set_sensitive(enabled)
        select.get_accessible().set_name(f"{action_name} · {name}")
        self.items[identity] = select
        select.set_valign(Gtk.Align.CENTER)
        row.pack_end(select, False, False, 0)
        tile.pack_start(row, False, False, 0)
        self.body.add(tile)
        return tile

    def wifi(self, state, details):
        if not state:
            self.note(self.tr("Wi-Fi is unavailable", "Wi-Fi недоступний"))
            return
        self.radio("Wi-Fi", state["enabled"], state["hardware"], "wifi", (), ["wlan", "scan"])
        if not state["enabled"]:
            return
        rows = details.get("rows", ())
        if not rows:
            self.note(self.tr("No visible networks", "Немає видимих мереж"))
        for network in rows:
            connected = network["connected"]
            symbol = f"network-wireless-signal-{('none', 'weak', 'ok', 'good', 'excellent')[network['bars']]}-symbolic"
            subtitle = (self.tr("Connected", "Під’єднано") if connected else
                        " · ".join([network["security"], network["band"]]))
            action = self.tr("Disconnect", "Від’єднати") if connected else self.tr("Connect", "Під’єднати")
            card = self.row(network["target"], network["ssid"], subtitle, symbol, action,
                            lambda item=network: self.join(item), "mint" if connected else "sky",
                            connected or network["supported"], secure=network["secure"] and not connected)
            if network["supported"] and network["secure"] and not connected and not network["saved"]:
                target = network["target"]
                self.network_cards[target] = card
                self.network_names[target] = network["ssid"]
                select = self.items[target]
                select.get_child().destroy()
                states = Gtk.Stack(transition_type=Gtk.StackTransitionType.NONE)
                states.add_named(label(action), "connect")
                states.add_named(mark(icon("chevron-up", 20), "ml-chrome-glyph"), "collapse")
                select.add(states)

    def clear_prompt(self):
        target = self.prompt_target
        replace_contents(self.prompt)
        self.prompt.hide()
        if parent := self.prompt.get_parent():
            parent.remove(self.prompt)
        self.prompt_target = None
        self.password_entry = self.password_reveal = None
        self.items.pop("password-reveal", None)
        if target is not None and target in self.network_cards:
            self.update_network_prompt_toggle(target)
        if not self.closed:
            self.resize()

    def update_network_prompt_toggle(self, target):
        action = self.items[target]
        expanded = target == self.prompt_target
        action.get_child().set_visible_child_name("collapse" if expanded else "connect")
        title = (self.tr("Collapse password form", "Згорнути форму пароля") if expanded else
                 self.tr("Connect", "Під’єднати"))
        action.set_tooltip_text(title)
        action.get_accessible().set_name(f"{title} · {self.network_names[target]}")

    def join(self, network):
        identity = network["target"]
        collapse = identity == self.prompt_target
        self.clear_prompt()
        if collapse:
            return
        if network["connected"]:
            self.send(["wlan", "disconnect", identity])
        elif network["saved"] or not network["secure"]:
            self.send(["wlan", "join", identity, "-"])
        elif identity in self.network_cards:
            self.note(self.tr("Password for ", "Пароль для ") + network["ssid"], self.prompt)
            entry = mark(Gtk.Entry(visibility=False, max_length=128), "ml-detail-control")
            entry.get_accessible().set_name(self.tr("Wi-Fi password", "Пароль Wi-Fi"))
            self.password_entry = entry
            field = Gtk.Box(spacing=6)
            field.pack_start(entry, True, True, 0)

            reveal_button = mark(Gtk.ToggleButton(), "ml-button", "ml-detail-control", "ml-password-reveal")
            reveal_button.add(mark(icon("eye"), "ml-chrome-glyph"))

            def reveal(widget):
                visible = widget.get_active()
                entry.set_visibility(visible)
                title = (self.tr("Hide password", "Приховати пароль") if visible else
                         self.tr("Show password", "Показати пароль"))
                widget.set_tooltip_text(title)
                widget.get_accessible().set_name(title)

            reveal_button.connect("toggled", reveal)
            reveal(reveal_button)
            field.pack_start(reveal_button, False, False, 0)
            self.password_reveal = self.items["password-reveal"] = reveal_button

            def submit():
                secret = entry.get_text()
                if secret:
                    entry.set_text("")
                    self.clear_prompt()
                    self.send(["wlan", "join", identity, secret.encode("utf-8").hex()])

            entry.connect("activate", lambda _: submit())
            buttons = Gtk.Box(spacing=6)
            buttons.pack_end(mark(detail_action(self.tr("Connect", "Під’єднати"), submit),
                                  "ml-chrome-tile", "ml-apricot"), False, False, 0)

            def cancel():
                self.clear_prompt()
                if select := self.items.get(identity):
                    select.grab_focus()

            buttons.pack_end(detail_action(self.tr("Cancel", "Скасувати"), cancel), False, False, 0)
            self.prompt.add(field)
            self.prompt.add(buttons)
            self.prompt_target = identity
            self.update_network_prompt_toggle(identity)
            self.network_cards[identity].pack_start(self.prompt, False, False, 0)
            self.prompt.show()
            for child in self.prompt.get_children():
                child.show_all()
            entry.grab_focus()
            self.resize()

    def filter_devices(self, entry=None):
        if entry is not None:
            self.device_filter = entry.get_text()
        term = self.device_filter.casefold().strip()
        matched = False
        for card, text in self.device_rows:
            visible = term in text
            card.set_visible(visible)
            matched |= visible
        if self.no_matching_devices is not None:
            self.no_matching_devices.set_visible(bool(term) and not matched)
        if entry is not None:
            self.resize()

    def bluetooth(self, state, details):
        if not state:
            self.note(self.tr("Bluetooth is unavailable", "Bluetooth недоступний"))
            return
        adapter = details.get("adapter", state["path"])
        scanning = details.get("scanning", False)
        entry = mark(Gtk.SearchEntry(width_chars=10, max_width_chars=16, sensitive=state["powered"]),
                     "ml-detail-control", "ml-device-filter")
        title = self.tr("Search for devices", "Пошук пристроїв")
        entry.set_placeholder_text(title)
        entry.get_accessible().set_name(title)
        entry.set_text(self.device_filter)
        entry.connect("changed", self.filter_devices)
        self.items["device-filter"] = entry
        self.radio("Bluetooth", state["powered"], True, "bluetooth", [state["path"]],
                   ["bluez", "stop" if scanning else "scan", adapter], scanning, filter_entry=entry)
        if not state["powered"]:
            return
        kinds = {"keyboard": "keyboard", "mouse": "mouse", "phone": "smartphone-symbolic", "audio": "headphones"}
        rows = details.get("rows", ())
        if not rows:
            self.note(self.tr("No devices found", "Пристроїв не знайдено"))
        for device in rows:
            name, address = device.get("name"), device.get("address")
            if not name or not address:
                continue
            connected, paired = device["connected"], device["paired"]
            verb = "disconnect" if connected else "connect" if paired else "pair"
            title = {"disconnect": ("Disconnect", "Від’єднати"), "connect": ("Connect", "Під’єднати"),
                     "pair": ("Pair", "Створити пару")}[verb]
            subtitle = (self.tr("Connected", "Під’єднано") if connected else self.tr("Paired", "У парі") if paired
                        else self.tr("Available", "Доступно"))
            if 0 <= device["battery"] <= 100:
                subtitle += f" · {device['battery']}%"
            card = self.row(address, name, subtitle, kinds.get(device["kind"], "bluetooth"), self.tr(*title),
                            lambda action=verb, target=address: self.send(["bluez", action, adapter, target]),
                            "mint" if connected else "apricot" if paired else "sky")
            self.device_rows.append((card, f"{name} {address} {subtitle}".casefold()))
        if self.device_rows:
            self.no_matching_devices = self.note(self.tr("No matching devices", "Немає відповідних пристроїв"))
            self.no_matching_devices.set_no_show_all(True)
        if details.get("error"):
            self.error_text(details["error"])
        if prompt := details.get("prompt"):
            card = detail_tile(Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6), "lavender")
            details = Gtk.Box(spacing=8)
            details.pack_start(mark(icon("bluetooth", 22), "ml-chrome-glyph"), False, False, 0)
            words = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
            words.add(mark(label(prompt["name"], xalign=0, ellipsize=Pango.EllipsizeMode.END), "ml-detail-title"))
            if prompt["code"]:
                words.add(label(self.tr("Code", "Код") + " · " + str(prompt["code"]), xalign=0))
            details.pack_start(words, True, True, 0)
            card.pack_start(details, False, False, 0)
            actions = Gtk.Box(spacing=6)
            if prompt["kind"] != 2:
                confirm = detail_action(self.tr("Confirm", "Підтвердити"),
                                        lambda: self.send(["bluez", "answer", adapter, prompt["token"], "yes"]))
                mark(confirm, "ml-detail-state-action", "ml-lavender")
                self.items["pair-confirm"] = confirm
                actions.pack_end(confirm, False, False, 0)
            actions.pack_end(detail_action(self.tr("Cancel", "Скасувати"),
                             lambda: self.send(["bluez", "answer", adapter, prompt["token"], "no"])), False, False, 0)
            card.pack_start(actions, False, False, 0)
            self.body.add(card)

    def audio(self, state, details):
        inline = self.panel_width() >= 350
        orientation = Gtk.Orientation.HORIZONTAL if inline else Gtk.Orientation.VERTICAL
        outputs = details.get("outputs", ())
        if outputs:
            row = detail_tile(Gtk.Box(orientation=orientation, spacing=8), "sky")
            title = label(self.tr("Output device", "Пристрій виведення"), xalign=0,
                          valign=Gtk.Align.CENTER, ellipsize=Pango.EllipsizeMode.END)
            row.pack_start(mark(title, "ml-detail-title"), False, False, 0)
            choices = mark(Gtk.ComboBoxText(), "ml-detail-device")
            choices.get_accessible().set_name(self.tr("Output device", "Пристрій виведення"))
            for cell in choices.get_cells():
                cell.set_property("ellipsize", Pango.EllipsizeMode.END)
                cell.set_property("max-width-chars", 20 if inline else 26)
            self.items["output"] = choices
            for output in outputs:
                key = f'{output["id"]}:{output["serial"]}'
                choices.append(key, output["name"][:64])
                if output["selected"]:
                    choices.set_active_id(key)
            def choose(widget):
                if active := widget.get_active_id():
                    self.send(["audio", "output", *active.split(":")])

            choices.connect("changed", choose)
            row.pack_start(choices, True, True, 0)
            self.body.add(row)
        else:
            self.note(self.tr("No audio outputs found", "Пристроїв виведення не знайдено"))
        if state:
            row = detail_tile(Gtk.Box(orientation=orientation, spacing=8), "mint")
            self.slider(row, "volume", self.tr("Output volume", "Гучність виведення"), state["percent"], ["volume"], inline)
            self.body.add(row)
        group = detail_tile(Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6), "lavender")
        group.pack_start(mark(label(self.tr("Applications", "Програми"), xalign=0), "ml-heading"), False, False, 0)
        streams = details.get("rows", ())
        if not streams:
            self.note(self.tr("No applications are playing audio", "Програми зараз не відтворюють звук"), group)
        for app in streams:
            key = app["id"], app["serial"]
            row = mark(Gtk.Box(spacing=8), "ml-detail-stream")
            glyph = mark(icon("speaker", 19), "ml-chrome-glyph", "ml-detail-app-icon")
            row.pack_start(glyph, False, False, 0)
            controls = Gtk.Box(orientation=orientation, spacing=6)
            self.slider(controls, key, app["name"], app["percent"], ["audio", "stream", *key], inline)
            row.pack_start(controls, True, True, 0)
            muted = app["muted"]
            action = self.tr("Unmute", "Увімкнути звук") if muted else self.tr("Mute", "Вимкнути звук")
            mute = detail_action(action, lambda identity=key, value="0" if muted else "1":
                                 self.send(["audio", "mute", *identity, value]),
                                 "speaker" if muted else "speaker-off", show_label=False)
            mark(mute.get_child(), "ml-chrome-glyph")
            mute.get_accessible().set_name(f"{action} · {app['name']}")
            mute.set_valign(Gtk.Align.CENTER)
            self.items["mute", *key] = mute
            row.pack_end(mute, False, False, 0)
            group.pack_start(row, False, False, 0)
        self.body.add(group)

    def slider(self, container, key, title, amount, command, inline):
        text = Gtk.Box(spacing=4)
        name = label(title, xalign=0, valign=Gtk.Align.CENTER, ellipsize=Pango.EllipsizeMode.END,
                     width_chars=12 if inline else -1, max_width_chars=12 if inline else 26)
        text.pack_start(name, True, True, 0)
        current = mark(label(f"{amount}%", width_chars=4, xalign=1), "ml-detail-level")
        if not inline:
            text.pack_end(current, False, False, 0)
        container.pack_start(text, False, False, 0)
        slider = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 0, 100, 1)
        slider.set_size_request(-1, CONTROL)
        self.items[key] = slider
        slider.set_draw_value(False)
        slider.set_value(amount)
        slider.get_accessible().set_name(title)

        def drag(_widget, event):
            self.dragging = event.type == Gdk.EventType.BUTTON_PRESS
            return False

        def update(widget):
            previous = self.slider_timers.pop(key, None)
            if previous:
                GLib.source_remove(previous[0])
            value = str(round(widget.get_value()))
            current.set_text(value + "%")
            words = [*command, value]

            def publish():
                self.slider_timers.pop(key, None)
                self.send(words)
                return GLib.SOURCE_REMOVE

            self.slider_timers[key] = (GLib.timeout_add(120, publish), words)

        slider.connect("button-press-event", drag)
        slider.connect("button-release-event", drag)
        slider.connect("grab-broken-event", drag)
        slider.connect("value-changed", update)
        container.pack_start(slider, inline, inline, 0)
        if inline:
            container.pack_end(current, False, False, 0)
