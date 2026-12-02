#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Monitor-local network, Bluetooth and playback panels."""
from gi.repository import GLib

from desktop_widgets import Gdk, Gtk, Pango, button, icon, label, mark, replace_contents


DETAILS = {"wifi": ("Wi-Fi", "Wi-Fi"), "bluetooth": ("Bluetooth", "Bluetooth"),
           "audio": ("Audio", "Звук")}
STATUS_DETAILS = {"wifi": "wifi", "bluetooth": "bluetooth", "volume": "audio"}


class QuickDetails:
    def __init__(self, bar, kind):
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
        back = button(self.tr("Quick settings", "Швидкі налаштування"), lambda: bar.open("quick"),
                      "go-previous-symbolic")
        bar.heading(self.tr(*DETAILS[kind]), back)
        self.body = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8, margin_end=2)
        self.scroller = mark(Gtk.ScrolledWindow(hscrollbar_policy=Gtk.PolicyType.NEVER,
                                                vscrollbar_policy=Gtk.PolicyType.AUTOMATIC,
                                                propagate_natural_height=True), "ml-scroll")
        self.scroller.add(self.body)
        bar.popup_body.pack_start(self.scroller, False, False, 0)
        self.prompt = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        self.prompt.set_no_show_all(True)
        bar.popup_body.pack_start(self.prompt, False, False, 0)
        self.error = mark(label(wrap=True, xalign=0, max_width_chars=32), "ml-muted")
        self.error.set_no_show_all(True)
        bar.popup_body.pack_start(self.error, False, False, 0)
        self.resize()
        self.refresh(bar.desktop.device)

    def resize(self):
        rect = self.bar.output["rect"]
        natural = self.body.get_preferred_size()[1]
        width = min(max(248, natural.width + 26), 366, rect["width"] - 16)
        limit = max(24, min(425, rect["height"] - self.bar.profile["height"] - 130))
        self.bar.popup_body.set_size_request(max(1, width), -1)
        self.scroller.set_min_content_height(-1)
        self.scroller.set_max_content_height(limit)
        self.scroller.set_min_content_height(max(1, min(natural.height, limit)))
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
        replace_contents(self.prompt)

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
        position = self.scroller.get_vadjustment().get_value()
        self.items.clear()
        replace_contents(self.body)
        if details is None:
            self.note(self.tr("Loading…", "Завантаження…"))
        else:
            {"wifi": self.wifi, "bluetooth": self.bluetooth, "audio": self.audio}[self.kind](status, details)
        self.body.show_all()
        if identity in self.items:
            self.items[identity].grab_focus()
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

    def radio(self, title, enabled, sensitive, service, suffix, scan, scanning=False):
        row = Gtk.Box(spacing=8)
        row.pack_start(label(self.tr("On", "Увімкнено") if enabled else self.tr("Off", "Вимкнено"), xalign=0), True, True, 0)
        switch = Gtk.Switch(active=enabled, sensitive=sensitive)
        switch.get_accessible().set_name(title)

        def change(_switch, on):
            self.send([service, "on" if on else "off", *suffix])
            return True

        switch.connect("state-set", change)
        self.items["radio"] = switch
        row.pack_end(switch, False, False, 0)
        text = self.tr("Stop", "Зупинити") if scanning else self.tr("Search", "Пошук")
        scan_button = button(text, lambda: self.send(scan), "view-refresh-symbolic", show_label=True)
        scan_button.set_sensitive(enabled and sensitive and bool(scan))
        self.items["search"] = scan_button
        row.pack_end(scan_button, False, False, 0)
        self.body.add(row)

    def row(self, identity, name, subtitle, symbol, action_name, action, enabled=True):
        row = Gtk.Box(spacing=8, margin_top=2, margin_bottom=2)
        row.pack_start(icon(symbol), False, False, 2)
        labels = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=2)
        labels.add(label(name, xalign=0, ellipsize=Pango.EllipsizeMode.END, max_width_chars=21))
        labels.add(mark(label(subtitle, xalign=0, ellipsize=Pango.EllipsizeMode.END, max_width_chars=21), "ml-muted"))
        row.pack_start(labels, True, True, 0)
        select = button(action_name, action, show_label=True)
        select.set_sensitive(enabled)
        select.get_accessible().set_name(f"{action_name} · {name}")
        self.items[identity] = select
        row.pack_end(select, False, False, 0)
        self.body.add(row)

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
            self.row(network["target"], network["ssid"], subtitle, symbol, action,
                     lambda item=network: self.join(item), connected or network["supported"])

    def clear_prompt(self):
        replace_contents(self.prompt)
        self.prompt.hide()
        self.resize()

    def join(self, network):
        self.clear_prompt()
        identity = network["target"]
        if network["connected"]:
            self.send(["wlan", "disconnect", identity])
        elif network["saved"] or not network["secure"]:
            self.send(["wlan", "join", identity, "-"])
        else:
            self.note(self.tr("Password for ", "Пароль для ") + network["ssid"], self.prompt)
            entry = Gtk.Entry(visibility=False, max_length=128)
            entry.get_accessible().set_name(self.tr("Wi-Fi password", "Пароль Wi-Fi"))

            def submit():
                secret = entry.get_text()
                if secret:
                    entry.set_text("")
                    self.clear_prompt()
                    self.send(["wlan", "join", identity, secret.encode("utf-8").hex()])

            entry.connect("activate", lambda _: submit())
            buttons = Gtk.Box(spacing=6)
            buttons.add(button(self.tr("Connect", "Під’єднати"), submit, show_label=True))
            buttons.add(button(self.tr("Cancel", "Скасувати"), self.clear_prompt, show_label=True))
            self.prompt.add(entry)
            self.prompt.add(buttons)
            self.prompt.show()
            for child in self.prompt.get_children():
                child.show_all()
            entry.grab_focus()
            self.resize()

    def bluetooth(self, state, details):
        if not state:
            self.note(self.tr("Bluetooth is unavailable", "Bluetooth недоступний"))
            return
        adapter = details.get("adapter", state["path"])
        scanning = details.get("scanning", False)
        self.radio("Bluetooth", state["powered"], True, "bluetooth", [state["path"]],
                   ["bluez", "stop" if scanning else "scan", adapter], scanning)
        if not state["powered"]:
            return
        kinds = {"keyboard": "input-keyboard-symbolic", "mouse": "input-mouse-symbolic",
                 "phone": "smartphone-symbolic", "audio": "audio-headphones-symbolic"}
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
            self.row(address, name, subtitle, kinds.get(device["kind"], "bluetooth-active-symbolic"), self.tr(*title),
                     lambda action=verb, target=address: self.send(["bluez", action, adapter, target]))
        if details.get("error"):
            self.error_text(details["error"])
        if prompt := details.get("prompt"):
            self.note(prompt["name"] + (f" · {prompt['code']}" if prompt["code"] else ""))
            actions = Gtk.Box(spacing=6)
            if prompt["kind"] != 2:
                actions.add(button(self.tr("Confirm", "Підтвердити"),
                                   lambda: self.send(["bluez", "answer", adapter, prompt["token"], "yes"]), show_label=True))
            actions.add(button(self.tr("Cancel", "Скасувати"),
                               lambda: self.send(["bluez", "answer", adapter, prompt["token"], "no"]), show_label=True))
            self.body.add(actions)

    def audio(self, state, details):
        outputs = details.get("outputs", ())
        if outputs:
            self.body.add(label(self.tr("Output device", "Пристрій виведення"), xalign=0))
            choices = mark(Gtk.ComboBoxText(), "ml-detail-device")
            choices.get_accessible().set_name(self.tr("Output device", "Пристрій виведення"))
            for cell in choices.get_cells():
                cell.set_property("ellipsize", Pango.EllipsizeMode.END)
                cell.set_property("max-width-chars", 26)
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
            self.body.add(choices)
        else:
            self.note(self.tr("No audio outputs found", "Пристроїв виведення не знайдено"))
        if state:
            self.slider("volume", self.tr("Output volume", "Гучність виведення"), state["percent"], ["volume"])
        self.body.add(mark(label(self.tr("Applications", "Програми"), xalign=0), "ml-heading"))
        streams = details.get("rows", ())
        if not streams:
            self.note(self.tr("No applications are playing audio", "Програми зараз не відтворюють звук"))
        for app in streams:
            key = app["id"], app["serial"]
            self.slider(key, app["name"], app["percent"], ["audio", "stream", *key])

    def slider(self, key, title, amount, command):
        text = Gtk.Box(spacing=4)
        text.pack_start(label(title, xalign=0, ellipsize=Pango.EllipsizeMode.END, max_width_chars=26), True, True, 0)
        current = label(f"{amount}%")
        text.pack_end(current, False, False, 0)
        self.body.add(text)
        slider = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 0, 100, 1)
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
        self.body.add(slider)
