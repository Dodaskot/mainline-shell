#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the staged mobile entry with real Wayland clients in a private seat."""
import argparse
from contextlib import ExitStack
import json
import os
import select
from pathlib import Path
import signal
import socket
import subprocess
import sys
import tempfile
import time

from PIL import Image

import ocr_text
from test_motion_wayland import process, sensor_reads
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


def exercise_landscape_panel(renderer, session, width, click, screenshot, scroll, drag, rotate, env, fixture, artifacts):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    # The Mobile launcher creates its own bus for the renderer and AT-SPI.
    prefix = b"DBUS_SESSION_BUS_ADDRESS="
    address, = (value[len(prefix):] for value in Path(f"/proc/{renderer}/environ").read_bytes().split(b"\0")
                if value.startswith(prefix))
    os.environ["DBUS_SESSION_BUS_ADDRESS"] = os.fsdecode(address)
    os.environ.pop("AT_SPI_BUS_ADDRESS", None)
    Atspi.init()

    def named(parent, name, role=None):
        try:
            parent.clear_cache()
            for index in range(parent.get_child_count()):
                child = parent.get_child_at_index(index)
                if child and child.get_name() == name and (role is None or child.get_role() == role):
                    return child
        except GLib.Error:
            return None

    app = wait_for(lambda: named(Atspi.get_desktop(0), "Mainline Shell", Atspi.Role.APPLICATION),
                   "Mobile accessibility tree", session)

    def page(name):
        return wait_for(lambda: named(app, name, Atspi.Role.FRAME), f"visible {name}", session)

    def element(parent, name, role=None):
        return wait_for(lambda: named(parent, name, role), f"visible {name}", session)

    def box(parent, name, role=None):
        rect = element(parent, name, role).get_extents(Atspi.CoordType.WINDOW)
        assert rect.width > 0 and rect.height > 0, (name, rect)
        return rect.x, rect.y, rect.width, rect.height

    def center(parent, name):
        x, y, w, h = box(parent, name)
        return x + w // 2, y + h // 2

    def fixed_controls(panel):
        switches = ("Wi-Fi, On", "Bluetooth, On") if fixture else ("Wi-Fi, Unavailable", "Bluetooth, Unavailable")
        metrics = {name: box(panel, name) for name in ("Controls", "Notifications", "Settings", "Close", *switches)}
        assert all(row[2] >= 48 and row[3] == 48 for row in metrics.values()), metrics
        return metrics

    home = page("Home")
    click(*center(home, "Panel"))
    panel = page("Panel")
    time.sleep(.4)  # The shade position changes during its 240 ms open animation.
    controls = {name: center(panel, name) for name in ("Controls", "Notifications", "Apps", "Home")}
    landscape = fixed_controls(panel)
    screenshot("landscape-panel-controls")
    # The bar is Home and Apps (and the open applications between them): no Windows or Panel key.
    assert controls["Apps"][0] < width * .45 and controls["Home"][0] < width * .45, ("navigation must stay left", controls)
    assert controls["Home"][1] < controls["Apps"][1], ("Home tops the column, Apps ends it", controls)
    assert named(panel, "Windows") is None, "the bar offers no Windows key"
    assert controls["Controls"][0] > width * .55 and controls["Notifications"][0] > width * .62, (
        "Panel tabs must be on the right", controls)

    click(*controls["Notifications"])
    element(panel, "History")
    screenshot("landscape-panel-notifications")
    time.sleep(.4)
    notices_controls = center(panel, "Controls")
    click(*notices_controls)
    element(panel, "Brightness", Atspi.Role.SLIDER)
    time.sleep(.4)
    screenshot("landscape-panel-controls-returned")
    scroll(width - 28, 240, 40)
    wait_for(lambda: named(panel, "Outputs"), "scroll reveals Outputs", session)
    screenshot("landscape-panel-scrolled")
    scroll(width - 28, 240, -40)
    fixed_controls(panel)

    width, height = rotate()
    time.sleep(.4)  # Output resize must settle before comparing the actual touch bounds.
    portrait = fixed_controls(panel)
    wifi_metrics = None
    bluetooth_metrics = None
    screenshot("portrait-panel-controls")
    if fixture:
        for name in ("Wi-Fi", "Bluetooth"):
            click(*center(panel, f"{name}, On"))
            element(panel, f"{name}, Off")
            click(*center(panel, f"{name}, Off"))
            element(panel, f"{name}, On")
        x, y, w, h = box(panel, "Volume", Atspi.Role.SLIDER)
        assert h == 48, (x, y, w, h)
        click(x + 14 + (w - 28) // 4, y + h // 2)
        def volume():
            return subprocess.check_output(["wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"],
                                           env=env, text=True, timeout=2).startswith("Volume: 0.25")
        wait_for(volume, "25% volume on private PipeWire sink", session)
        screenshot("portrait-panel-volume")
        click(*center(panel, "Wi-Fi"))
        wifi = page("Wi-Fi")
        element(wifi, "Private")
        screenshot("portrait-panel-wifi-details")
        click(*center(wifi, "Private"))
        credentials = page("Join a network")
        actions = ("Cancel", "Connect", "Keyboard", "PASSWORD", "Show")
        wifi_metrics = {name: box(credentials, name) for name in actions}
        assert all(rect[3] == 48 for rect in wifi_metrics.values()), wifi_metrics
        assert element(credentials, "PASSWORD").get_role() == Atspi.Role.PUSH_BUTTON
        assert not element(credentials, "Connect").get_state_set().contains(Atspi.StateType.ENABLED)
        keys = {"e": 18, "h": 35, "i": 23, "d": 32, "k": 37, "l": 38, "n": 49, "o": 24, "s": 31,
                "t": 20, "y": 21, "-": 12}
        work = Path(env["XDG_RUNTIME_DIR"]).parent
        radio_log = artifacts / "radios.log"
        with subprocess.Popen([build_input(work)], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              text=True, bufsize=1) as keyboard:
            try:
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"

                def press(code):
                    for command in (f"k {code} 1", f"k {code} 0"):
                        keyboard.stdin.write(command + "\n")
                        keyboard.stdin.flush()
                        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"

                press(28)  # Return in an empty password field must leave a secured prompt open.
                screenshot("wifi-empty-password")
                assert not element(credentials, "Connect").get_state_set().contains(Atspi.StateType.ENABLED)
                assert "accepted secured" not in radio_log.read_text()
                assert "64 hexadecimal digits" in credentials.get_description()
                for _ in range(64):
                    press(2)
                wait_for(lambda: element(credentials, "Connect").get_state_set().contains(Atspi.StateType.ENABLED),
                         "64 hexadecimal digits enable Connect", session)
                press(keys["s"])
                wait_for(lambda: not element(credentials, "Connect").get_state_set().contains(Atspi.StateType.ENABLED),
                         "invalid longer credential disables Connect", session)
                click(*center(credentials, "Cancel"))
                wifi = page("Wi-Fi")
                click(*center(wifi, "Private"))
                credentials = page("Join a network")
                assert not element(credentials, "Connect").get_state_set().contains(Atspi.StateType.ENABLED)
                for char in "test-key-only":
                    press(keys[char])
                wait_for(lambda: element(credentials, "Connect").get_state_set().contains(Atspi.StateType.ENABLED),
                         "valid secured passphrase enables Connect", session)
                screenshot("wifi-masked-password")
                click(*center(credentials, "Show"))
                element(credentials, "Hide")
                visible_password = element(credentials, "PASSWORD")
                assert not any(interface.endswith(("Text", "EditableText")) for interface in visible_password.get_interfaces())
                assert all(credentials.get_child_at_index(i).get_name() != "test-key-only"
                           for i in range(credentials.get_child_count()))
                click(*center(credentials, "Hide"))
                element(credentials, "Show")
                rotate("0", (320, 520))
                compact_actions = {name: box(credentials, name) for name in actions}
                assert all(rect[3] == 48 and rect[1] + rect[3] <= 520
                           for rect in compact_actions.values()), compact_actions
                assert element(credentials, "Connect").get_state_set().contains(Atspi.StateType.ENABLED)
                screenshot("wifi-masked-password-compact")
                rotate("0", (640, 360))
                actions_after_rotate = {name: box(credentials, name) for name in actions}
                assert all(rect[3] == 48 for rect in actions_after_rotate.values()), actions_after_rotate
                assert element(credentials, "Connect").get_state_set().contains(Atspi.StateType.ENABLED)
                screenshot("wifi-masked-password-landscape")
                click(*center(credentials, "Keyboard"))
                assert box(credentials, "Connect")[3] == 48
                screenshot("wifi-password-ime-closed")
                click(*center(credentials, "Connect"))
                wifi = page("Wi-Fi")
                wait_for(lambda: "accepted secured" in radio_log.read_text(), "private secured association", session)

                rotate()
                click(*center(wifi, "Other network"))
                credentials = page("Join a network")
                assert box(credentials, "NETWORK NAME")[3] == box(credentials, "Next")[3] == 48
                assert not element(credentials, "Next").get_state_set().contains(Atspi.StateType.ENABLED)
                for char in "hidnet":
                    press(keys[char])
                wait_for(lambda: element(credentials, "Next").get_state_set().contains(Atspi.StateType.ENABLED),
                         "valid hidden SSID enables Next", session)
                screenshot("wifi-hidden-ssid")
                click(*center(credentials, "Next"))
                wait_for(lambda: element(credentials, "Connect").get_state_set().contains(Atspi.StateType.ENABLED),
                         "open hidden network may connect with no passphrase", session)
                screenshot("wifi-hidden-profile")
                click(*center(credentials, "Connect"))
                wifi = page("Wi-Fi")
                wait_for(lambda: "accepted hidden" in radio_log.read_text(), "private hidden association", session)
            finally:
                keyboard.terminate()
        wifi_metrics = {"portrait_lp": wifi_metrics, "compact_lp": compact_actions,
                        "landscape_lp": actions_after_rotate, "passwd_nodes_have_no_text": True,
                        "secured_and_hidden_join": True}
        click(*center(wifi, "Back"))
        click(*center(page("Home"), "Panel"))
        time.sleep(.4)
        click(*center(page("Panel"), "Bluetooth"))
        bluetooth = page("Bluetooth")
        screenshot("portrait-panel-bluetooth-details")

        def pairing(title, description, has_pair, capture, device="Mouse"):
            wait_for(lambda: named(bluetooth, device), "pairable fixture device", session)
            click(*center(bluetooth, device))
            element(bluetooth, "Pair")
            click(*center(bluetooth, "Pair"))
            modal = page(title)
            wait_for(lambda: description in modal.get_description(), "pairing instructions", session)
            actions = ("Cancel", "Pair") if has_pair else ("Cancel",)
            bounds = {name: box(modal, name) for name in actions}
            assert all(rect[2] >= 48 and rect[3] == 48 for rect in bounds.values()), bounds
            if not has_pair:
                assert not named(modal, "Pair")
            expected_code = description != "Allow this device to pair?"
            assert ("348 512" in modal.get_description()) == expected_code
            assert device in modal.get_description()
            assert not named(modal, device), "underlying device list must stay out of the modal accessibility tree"
            screenshot(capture)
            return modal,bounds

        modal,consent_bounds = pairing("Pair this device?", "Allow this device to pair?", True, "bluetooth-consent")
        click(*center(modal, "Cancel"))
        wait_for(lambda: "canceled RequestAuthorization" in radio_log.read_text(), "BlueZ consent canceled", session)
        bluetooth = page("Bluetooth")
        rotate("0", (320, 520))
        modal,comparison_bounds = pairing("Pair this device?", "Check that the device shows the same code", True,
                                         "bluetooth-comparison-compact")
        with subprocess.Popen([build_input(work)], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              text=True, bufsize=1) as keyboard:
            try:
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"
                for cmd in ("k 158 1", "k 158 0"):  # Linux Back on the active Wayland hardware seat.
                    keyboard.stdin.write(cmd + "\n")
                    keyboard.stdin.flush()
                    assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"
            finally:
                keyboard.terminate()
        wait_for(lambda: "canceled RequestConfirmation" in radio_log.read_text(), "BlueZ comparison canceled by Back", session)
        bluetooth = page("Bluetooth")
        rotate("0", (640, 360))
        modal,keyboard_bounds = pairing("Connect the keyboard?", "Type this code on the keyboard and press Enter", False,
                                       "bluetooth-keyboard-landscape", device="Keyboard")
        assert "Waiting..." in modal.get_description()
        click(*center(modal, "Cancel"))
        wait_for(lambda: "canceled DisplayPasskey" in radio_log.read_text(), "keyboard pairing canceled by BlueZ", session)
        bluetooth = page("Bluetooth")
        rotate()
        modal,_ = pairing("Pair this device?", "Allow this device to pair?", True, "bluetooth-consent-final")
        click(*center(modal, "Pair"))
        wait_for(lambda: "accepted RequestAuthorization" in radio_log.read_text(), "BlueZ approved consent", session)
        bluetooth = page("Bluetooth")
        bluetooth_metrics = {"consent_lp": consent_bounds, "comparison_compact_lp": comparison_bounds,
                             "keyboard_landscape_lp": keyboard_bounds, "cancel_and_back": True, "paired": True}
        click(*center(bluetooth, "Back"))
        click(*center(page("Home"), "Panel"))
        time.sleep(.4)

    click(*center(page("Panel"), "Close"))
    page("Home")
    # The Panel is a shade that comes down from the top edge and settles compact: its header under the status bar,
    # the brightness its last row and the handle under that. A swipe up from the handle folds it back.
    drag(width // 2, 6, height // 2)
    panel = page("Panel")
    time.sleep(.4)
    _, y, _, _ = box(panel, "Close")
    assert y < 80, ("the shade hangs from the top", y)
    _, y, _, h = box(panel, "Brightness", Atspi.Role.SLIDER)
    assert y + h < height // 2 + 140 and named(panel, "Volume") is None, ("a top swipe opens it compact", y, h)
    drag(width // 2, y + h + 10, 6)
    page("Home")
    return {"controls": controls, "notifications_controls": notices_controls, "landscape_lp": landscape,
            "portrait_lp": portrait, "wheel_reveals_outputs": True, "top_swipe_and_handle_dismiss": True,
            "private_radios_and_audio": fixture, "wifi_credentials": wifi_metrics,
            "bluetooth_pairing": bluetooth_metrics}



def initial_mobile_output(compositor, control, env, result):
    # Check the first advertised output with no session command. A separate
    # startup client cannot set the scale before this query or after a replug.
    command = [compositor, "--headless-test"]
    with process(command, dict(env, MAINLINE_SHELL_SESSION_PROFILE="mobile", WLR_HEADLESS_OUTPUTS="1"),
                 result / "initial-mobile-output.log") as session:
        runtime = Path(env["XDG_RUNTIME_DIR"])
        display = wait_for(lambda: next((path for path in runtime.glob("wayland-*")
                                         if path.is_socket()), None), "initial mobile output socket", session)
        query_env = dict(env, WAYLAND_DISPLAY=display.name)
        state = json.loads(subprocess.check_output([control, "state"], env=query_env, timeout=3))
        head, = state["outputs"]
        assert head["scale"] == 2, head
        assert head["rect"]["width"] == 640 and head["rect"]["height"] == 360, head
        return head


def exercise_home_apps(session, click, screenshot, rotate, scroll, resize=None):
    from gi.repository import Atspi, GLib

    def named(parent, name, role=None):
        try:
            parent.clear_cache()
            return next((child for index in range(parent.get_child_count())
                         if (child := parent.get_child_at_index(index)) and child.get_name() == name
                         and (role is None or child.get_role() == role)), None)
        except GLib.Error:
            return None

    registry = Atspi.get_desktop(0)
    app = wait_for(lambda: named(registry, "Mainline Shell", Atspi.Role.APPLICATION),
                   "Home and Apps accessibility tree", session)

    def frame(name):
        return wait_for(lambda: named(app, name, Atspi.Role.FRAME), name, session)

    def box(node):
        rect = node.get_extents(Atspi.CoordType.WINDOW)
        return rect.x, rect.y, rect.width, rect.height

    def element(parent, name, role=None):
        return wait_for(lambda: named(parent, name, role), name, session)

    def tap(parent, name, role=None):
        def center():
            node = named(parent, name, role)
            if node is None:
                return None
            try:
                x, y, width, height = box(node)
            except GLib.Error:
                return None
            # A redraw can retire this AT-SPI object between lookup and GetExtents.
            if width > 0 and height > 0:
                return x + width // 2, y + height // 2

        click(*wait_for(center, f"visible bounds for {name}", session))

    home = frame("Home")
    resting_dock = {name: box(element(home, name)) for name in ("Home", "Apps")}
    left, right = resting_dock["Home"], resting_dock["Apps"]
    assert left[2:] == right[2:] == (50, 58), resting_dock
    assert right[0] - left[0] == 56 and left[0] + right[0] + right[2] == 360, resting_dock
    favorites = {name: box(element(home, name)) for name in ("Files", "Browser")}
    assert favorites["Files"][2:] == favorites["Browser"][2:], favorites
    assert favorites["Files"][2] == 158 and favorites["Files"][3] >= 100, favorites
    assert box(element(home, "Settings"))[2:] == (48, 48)
    home_search = box(element(home, "Search applications"))
    assert home_search[2] == 328 and home_search[3] >= 48, home_search
    screenshot("home-logical-portrait")
    scroll(156, 474, 380)
    favorites.update({name: box(element(home, name)) for name in ("Terminal", "Player")})
    assert [favorites[n][0] for n in ("Terminal", "Player")] == [favorites[n][0] for n in ("Files", "Browser")]
    assert all(favorites[n][2:] == (158, 140) for n in ("Terminal", "Player")), favorites
    scroll(156, 473, -380)
    wait_for(lambda: named(home, "Settings"), "Home returned to the small Settings control", session)
    tap(home, "Edit favorites")
    element(home, "Done")
    screenshot("home-edit-favorites")
    tap(home, "Done")

    tap(home, "Apps")
    apps = frame("Applications")
    search = element(apps, "Search applications", Atspi.Role.ENTRY)
    portrait_search = box(search)
    assert portrait_search[3] == 48, portrait_search
    apps_before = {name: box(element(apps, name, Atspi.Role.PUSH_BUTTON))
                   for name in ("Files", "Browser", "Terminal", "Player")}
    assert {extent[2:] for extent in apps_before.values()} == {(101, 104)}, apps_before
    assert len({apps_before[name][0] for name in ("Files", "Browser", "Terminal")}) == 3, apps_before
    screenshot("apps-logical-portrait")

    tap(apps, "Search applications", Atspi.Role.ENTRY)
    # The Recovery's keyboard: five rows of one height, Shift and Delete beside the last letters, a wide Space.
    keys = {name: box(element(apps, name)) for name in ("1", "q", "a", "Shift", "z", "Backspace", "EN", "Space", ".", "Enter")}
    assert len({extent[3] for extent in keys.values()}) == 1 and keys["Enter"][3] >= 48, keys
    assert keys["1"][1] < keys["q"][1] < keys["a"][1] < keys["z"][1] < keys["Space"][1], keys
    assert keys["Shift"][1] == keys["z"][1] == keys["Backspace"][1] and keys["Shift"][0] < keys["z"][0] < keys["Backspace"][0], keys
    assert keys["EN"][1] == keys["Space"][1] == keys["."][1] == keys["Enter"][1], keys
    assert keys["Space"][2] >= 3 * keys["q"][2] and keys["Backspace"][2] > keys["Shift"][2] > keys["q"][2], keys
    tap(apps, "q")
    wait_for(lambda: Atspi.Text.get_text(element(apps, "Search applications", Atspi.Role.ENTRY), 0, -1) == "q",
             "typed launcher query", session)
    screenshot("apps-ime-portrait")

    rotate("normal")
    apps = frame("Applications")
    def focused_search():
        node = named(apps, "Search applications", Atspi.Role.ENTRY)
        return node if node and Atspi.Text.get_text(node, 0, -1) == "q" and box(node)[3] == 48 else None
    search = wait_for(focused_search, "preserved query after rotation", session)
    landscape_search = box(search)
    assert Atspi.Text.get_caret_offset(search) == 1
    keyboard = element(apps, "Enter")
    ime_action = box(keyboard)
    # Beside the results in a short landscape every row shares the height left, Enter's too.
    assert ime_action[3] == box(element(apps, "q"))[3] >= 24 and ime_action[0] > landscape_search[0] + landscape_search[2], ime_action
    screenshot("apps-ime-landscape")
    tap(apps, "w")
    wait_for(lambda: Atspi.Text.get_text(element(apps, "Search applications", Atspi.Role.ENTRY), 0, -1) == "qw",
             "launcher keyboard still enters text after rotation", session)
    tap(apps, "Enter")
    wait_for(lambda: named(apps, "Enter") is None, "launcher keyboard dismissed", session)
    tap(apps, "Clear")
    rotate("90")
    apps = frame("Applications")
    element(apps, "Files")
    # The rotated layout may still be settling when the first tap lands: the navigation's Home must
    # open Home within a second of a tap, and a tap that fell between two layouts is repeated once.
    tap(apps, "Home")
    try:
        wait_for(lambda: named(app, "Home", Atspi.Role.FRAME), "Home after the first tap", session, timeout=3)
    except RuntimeError:
        tap(frame("Applications"), "Home")
    frame("Home")
    matrix = {}
    language_matrix = {}
    short_search = {}
    if resize:
        # Favourites span the canvas: one column under 292 lp of content, two across a phone, 3:2 within 140-176 lp.
        for width, height, columns, card_width, card_height in (
                (320, 800, 1, 288, 176), (360, 800, 2, 158, 140),
                (412, 915, 2, 184, 140), (540, 1204, 2, 248, 165),
                (636, 1386, 2, 296, 176), (540, 500, 2, 248, 165), (800, 1280, 2, 338, 176)):
            resize(width, height)
            home = frame("Home")
            phone_portrait = (width, height) in ((540, 1204), (636, 1386))
            count = 4 if phone_portrait else columns
            def reflowed():
                cards = [named(home, name) for name in ("Files", "Browser", "Terminal", "Player")[:count]]
                if not all(cards):
                    return None
                bounds = [box(card) for card in cards]
                # On a short viewport the tiles below the clock and search are cut by the page's fold.
                def sized(item):
                    return item[2] == card_width and (item[3] == card_height or 0 < item[3] < card_height and height < 700)
                return bounds if all(sized(item) for item in bounds) else None
            bounds = wait_for(reflowed, f"{columns} Home columns at {width} lp", session)
            first_row = bounds[:columns]
            assert len({item[0] for item in first_row}) == columns and len({item[1] for item in first_row}) == 1
            if phone_portrait:
                second_row = bounds[columns:]
                assert [item[0] for item in second_row] == [item[0] for item in first_row], bounds
                assert second_row[0][1] == second_row[1][1] > first_row[0][1], bounds
            assert box(element(home, "Settings"))[2:] == (48, 48)
            assert box(element(home, "Search applications"))[3] >= 48
            screenshot(f"home-logical-{width}x{height}")
            tap(home, "Apps")
            apps = frame("Applications")
            assert box(element(apps, "Search applications", Atspi.Role.ENTRY))[3] == 48
            screenshot(f"apps-logical-{width}x{height}")
            tap(apps, "Home")
            matrix[f"{width}x{height}"] = bounds

        resize(360, 400)
        tap(frame("Home"), "Apps")
        apps = frame("Applications")
        tap(apps, "Search applications", Atspi.Role.ENTRY)
        for character, expected in zip("ter", ("t", "te", "ter")):
            tap(apps, character)
            wait_for(lambda: Atspi.Text.get_text(element(apps, "Search applications", Atspi.Role.ENTRY), 0, -1)
                     == expected, f"short launcher query {expected}", session)

        def result_with_keyboard(side):
            field = named(apps, "Search applications", Atspi.Role.ENTRY)
            result = named(apps, "Terminal", Atspi.Role.PUSH_BUTTON)
            first_key = named(apps, "1")
            enter = named(apps, "Enter")
            if not all((field, result, first_key, enter)):
                return None
            search, tile, key, submit = map(box, (field, result, first_key, enter))
            fits = tile[0] + tile[2] <= key[0] if side else tile[1] + tile[3] <= key[1]
            if not fits or search[3] != 48 or submit[3] != key[3] or submit[3] < 24 or tile[3] < 48:
                return None
            if Atspi.Text.get_text(field, 0, -1) != "ter" or Atspi.Text.get_caret_offset(field) != 3:
                return None
            return {"search": search, "result": tile, "first_key": key, "enter": submit}

        short_search["360x400"] = wait_for(lambda: result_with_keyboard(False), "complete compact search result", session)
        assert short_search["360x400"]["result"][3] == 48
        screenshot("apps-ime-compact-result")
        resize(540, 500)
        short_search["540x500"] = wait_for(lambda: result_with_keyboard(True), "search result beside keyboard", session)
        screenshot("apps-ime-side-result")
        resize(636, 1386)
        short_search["636x1386"] = wait_for(lambda: result_with_keyboard(False), "restored search with keyboard", session)
        assert short_search["636x1386"]["result"][2:] == (90, 104)
        tap(apps, "Enter")
        wait_for(lambda: named(apps, "Enter") is None, "restored search without keyboard", session)
        assert Atspi.Text.get_text(element(apps, "Search applications", Atspi.Role.ENTRY), 0, -1) == "ter"
        tap(apps, "Clear")
        tap(apps, "Home")

        def language_route(settings, group, title):
            tap(frame("Home"), settings)
            tap(frame(settings), group)
            tap(frame(group), title)
            return frame(title)

        languages = ("English", "Українська", "Deutsch", "Español", "Français", "Polski")

        def choices(title, columns, width):
            page = frame(title)

            def reflowed():
                nodes = [named(page, name, Atspi.Role.RADIO_BUTTON) for name in languages]
                if not all(nodes):
                    return None
                bounds = [box(node) for node in nodes]
                if any(rect[2:] != (width, 60) for rect in bounds):
                    return None
                return bounds if len({rect[0] for rect in bounds}) == columns else None

            bounds = wait_for(reflowed, f"six 60 lp language choices in {columns} columns", session)
            # the language page has no bar; the status row's Panel key is the Panel's one key now
            assert named(page, "Apps") is None and named(page, "Home") is None
            return bounds

        resize(360, 800)
        language_route("Settings", "Input and navigation", "Language")
        time.sleep(.4)  # Capture the settled page after the Settings transition.
        for width, height in ((360, 800), (540, 1204)):
            resize(width, height)
            bounds = choices("Language", 1, width - 32)
            screenshot(f"language-{width}x{height}")
            language_matrix[f"{width}x{height}"] = bounds
        resize(360, 640)
        for transform in ("90", "270"):
            rotate(transform)
            bounds = choices("Language", 2, (640 - 32 - 12) // 2)
            assert bounds[0][1] == bounds[1][1] < bounds[2][1], bounds
            screenshot(f"language-rotation-{transform}")
            language_matrix[transform] = bounds
        resize(360, 420)
        language = frame("Language")
        def compact_language_ready():
            english = named(language, "English")
            return english and box(english)[2] == 328 and named(language, "Polski") is None

        wait_for(compact_language_ready, "short Language viewport with overflow", session)
        scroll(100, 274, 120)
        def polish_bounds():
            node = named(language, "Polski", Atspi.Role.RADIO_BUTTON)
            return box(node) if node and box(node)[3] == 60 else None

        language_matrix["compact_scrolled"] = wait_for(polish_bounds, "scroll to Polski", session)
        screenshot("language-compact-scrolled")
        resize(360, 800)
        choices("Language", 1, 328)
        assert element(frame("Language"), "English").get_state_set().contains(Atspi.StateType.CHECKED)
        tap(frame("Language"), "Deutsch", Atspi.Role.RADIO_BUTTON)
        tap(frame("Eingabe und Navigation"), "Sprache")
        choices("Sprache", 1, 328)
        assert element(frame("Sprache"), "Deutsch").get_state_set().contains(Atspi.StateType.CHECKED)
        time.sleep(.4)
        screenshot("language-german-selected")
        tap(frame("Sprache"), "English", Atspi.Role.RADIO_BUTTON)
        tap(frame("Input and navigation"), "Home")
        resize(640, 360)
        rotate("90")
    return {"favorites": favorites, "apps": apps_before, "home_search": home_search, "search": portrait_search,
            "landscape_search": landscape_search, "landscape_enter": ime_action, "query_survived_rotation": True,
            "continued_input_after_rotate": True, "viewport_matrix": matrix, "language_matrix": language_matrix,
            "short_search": short_search, "resting_dock": resting_dock}


def panel_fixture(work, env, result, stack):
    runtime = Path(env["XDG_RUNTIME_DIR"])
    config = Path(env["XDG_CONFIG_HOME"])
    for key in ("PIPEWIRE_REMOTE", "PIPEWIRE_CONFIG_DIR", "PIPEWIRE_CONFIG_NAME", "PULSE_SERVER"):
        env.pop(key, None)
    env.update(PIPEWIRE_RUNTIME_DIR=str(runtime), PULSE_RUNTIME_PATH=str(runtime / "pulse"))
    address = f"unix:path={work}/controls-bus"
    env["DBUS_SYSTEM_BUS_ADDRESS"] = address
    bus = stack.enter_context(process(["dbus-daemon", "--session", "--nofork", f"--address={address}"],
                                      env, result / "controls-bus.log"))
    wait_for((work / "controls-bus").is_socket, "isolated system service bus", bus)
    radio = stack.enter_context(process([sys.executable, "-B", Path(__file__).with_name("test_radios.py"), "service"],
                                        dict(env, DBUS_SESSION_BUS_ADDRESS=address, MAINLINE_TEST_BLUEZ_MODALS="1"),
                                        result / "radios.log"))
    wait_for(lambda: "ready" in (result / "radios.log").read_text(), "private radio service", radio)
    pipeconf = config / "pipewire/pipewire.conf.d"
    pipeconf.mkdir(parents=True)
    (pipeconf / "90-fixture.conf").write_text("""context.objects = [ { factory = adapter args = {
        factory.name = support.null-audio-sink node.name = "fixture-primary" node.description = "Fixture Speakers"
        media.class = Audio/Sink audio.position = [ FL FR ] } } ]
    """)
    pipe = stack.enter_context(process(["pipewire"], env, result / "pipewire.log"))
    wait_for((runtime / "pipewire-0").is_socket, "private PipeWire socket", pipe)
    stack.enter_context(process(["wireplumber", "--profile", "policy"], dict(env, DBUS_SESSION_BUS_ADDRESS=address),
                                result / "wireplumber.log"))
    def sink_ready():
        sink = subprocess.run(["wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"], env=env,
                              capture_output=True, timeout=2)
        return sink.returncode == 0
    wait_for(sink_ready, "private null audio sink", pipe)


def exercise(stage, control, result, home_apps_matrix=False, controls_fixture=False):
    with tempfile.TemporaryDirectory(prefix="mlm.") as directory, ExitStack() as stack:
        work = Path(directory)
        env = os.environ.copy()
        for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK", "DBUS_SESSION_BUS_ADDRESS"):
            env.pop(key, None)
        for key in ("HOME", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"):
            # The mobile launcher adds its own subdirectory and socket names.
            path = work / ("run" if key == "XDG_RUNTIME_DIR" else key.lower())
            path.mkdir(mode=0o700)
            env[key] = str(path)
        env.update(DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={work}/no-system-bus", GIO_USE_VFS="local",
                   LC_ALL="C.UTF-8", LANG="C.UTF-8", MAINLINE_TRACE_INPUT="1", MAINLINE_SHELL_PROFILE="1",
                   MAINLINE_SHELL_LIBDIR=str(stage / "lib/mainline-shell"), MAINLINE_SHELL_MOBILE_SCALE="2")
        settings = Path(env["XDG_CONFIG_HOME"]) / "mainline-shell"
        settings.mkdir(mode=0o700)
        (settings / "settings.json").write_text(json.dumps({
            "theme": "daylight", "language": 0, "effects": 2, "glass_motion": True, "glass_light": 0, "glass_height": 45,
        }))
        package_cache = Path(env["XDG_CACHE_HOME"]) / "mainline-shell"
        package_cache.mkdir(mode=0o700)
        (package_cache / "system-updates.json").write_text(json.dumps({
            "state": "ready", "count": 7, "checked_at": int(time.time()),
        }))
        sensor = work / "iio/iio:device0"
        sensor.mkdir(parents=True)
        for key, value in {"label": "accel-display", "in_accel_scale": "0.001",
                           "in_accel_x_raw": "0", "in_accel_y_raw": "0", "in_accel_z_raw": "9807"}.items():
            (sensor / key).write_text(value + "\n")
        axis = sensor / "in_accel_x_raw"
        env["MAINLINE_SHELL_IIO_ROOT"] = str(sensor.parent)
        if controls_fixture:
            panel_fixture(work, env, result, stack)
        initial = initial_mobile_output(stage / "lib/mainline-shell/mainline-compositor", control, env, result)

        log = result / "session.log"
        session = stack.enter_context(process([stage / "bin/mainline-shell-mobile", "--headless-test"], env, log))
        runtime = Path(env["XDG_RUNTIME_DIR"])
        display = wait_for(lambda: next((path for path in runtime.glob("ml-mobile.*/wayland-*")
                                         if path.is_socket()), None), "mobile Wayland socket", session)
        env["XDG_RUNTIME_DIR"], env["WAYLAND_DISPLAY"] = str(display.parent), display.name
        state_dir = display.parent / "mainline-shell"
        endpoint = wait_for(lambda: next(state_dir.glob("mobile-*.sock"), None), "mobile controller", session)
        pid_file = state_dir / "shell.pid"

        def renderer():
            try:
                return int(pid_file.read_text())
            except (OSError, ValueError):
                return None

        def state():
            return json.loads(subprocess.check_output([control, "state"], env=env, timeout=3))

        def output():
            return state()["outputs"][0]

        def windows():
            return state()["windows"]

        def action(data):
            with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as sender:
                sender.connect(str(endpoint))
                sender.send(data)

        def screenshot(name, text=None, *, segmentation=3):
            path = result / (name + ".png")
            subprocess.run(["grim", path], env=env, check=True, timeout=3)
            if text is None:
                return True
            actual = subprocess.check_output(["tesseract", path, "stdout", "--psm", str(segmentation)],
                                             env=dict(env, OMP_THREAD_LIMIT="1"),
                                             stderr=subprocess.DEVNULL, text=True, timeout=10)
            (result / (name + ".ocr.txt")).write_text(actual)
            # Case and spacing are not what these frames prove, and OCR of the Luma face may
            # lower a capital ("Apps windows Panel"). The whole phrase must still be painted.
            return ocr_text.contains(actual, text)

        first_renderer = wait_for(renderer, "layer shell readiness", session)
        modes = stage / "lib/mainline-shell/mainline-shell-output-modes"
        head = output()
        assert head["scale"] == 2, head
        width, height = (head["rect"][size] for size in ("width", "height"))
        assert (width, height) == (640, 360), head
        pointer = VirtualPointer(work, env)
        stack.callback(pointer.close)

        def move(x, y):
            pointer.send(f"move {x} {y} {width} {height}")

        def click(x, y):
            move(x, y)
            pointer.send("press")
            pointer.send("release")

        def swipe(x, start, end):
            move(x, start)
            pointer.send("press")
            for i in range(1, 7):
                move(x, start + (end - start) * i // 6)
                time.sleep(.023)
            pointer.send("release")

        def scroll(x, y, steps):
            move(x, y)
            pointer.send(f"scroll {steps}")

        def rotate_panel(angle="90", size=None):
            nonlocal head, width, height
            transform = "normal" if angle == "0" else angle
            expected = size or ((640, 360) if angle == "0" else (360, 640))
            if size:
                subprocess.run(["wlr-randr", "--output", head["name"], "--custom-mode",
                                f"{size[0]*2}x{size[1]*2}@60Hz", "--transform", transform, "--scale", "2"],
                               env=env, check=True, timeout=3)
            else:
                subprocess.run([modes, "--transform", head["name"], angle], env=env, check=True, timeout=3)
            def updated():
                current = output()
                dims = tuple(current["rect"][key] for key in ("width", "height"))
                return current if current["transform"] == transform and dims == expected else None
            head = wait_for(updated, "output rotation or resize", session)
            width, height = (head["rect"][key] for key in ("width", "height"))
            time.sleep(.36)
            return width, height

        landscape_panel = exercise_landscape_panel(first_renderer, session, width, click, screenshot,
                                                   scroll, swipe, rotate_panel, env, controls_fixture, result)
        landscape_panel["geometry"] = [640, 360]

        wait_for(lambda: screenshot("home", "Favorites"), "Home frame", session)
        wait_for(lambda: sensor_reads(axis, .3), "read-only IIO acquisition", session)

        def rotate_home(transform):
            nonlocal width, height
            subprocess.run([modes, "--transform", head["name"], "0" if transform == "normal" else transform], env=env, check=True, timeout=3)
            rotated = wait_for(lambda: output() if output()["transform"] == transform else None,
                               f"Home and Apps rotation {transform}", session)
            width, height = (rotated["rect"][size] for size in ("width", "height"))

        def resize_home(next_width, next_height):
            nonlocal width, height
            subprocess.run(["wlr-randr", "--output", head["name"], "--custom-mode",
                            f"{next_width * 2}x{next_height * 2}@60Hz", "--transform", "normal", "--scale", "2"],
                           env=env, check=True, timeout=4)
            wait_for(lambda: (output()["rect"]["width"], output()["rect"]["height"]) == (next_width, next_height),
                     f"Home and Apps viewport {next_width}x{next_height}", session)
            width, height = next_width, next_height

        home_apps = exercise_home_apps(session, click, screenshot, rotate_home, scroll,
                                       resize_home if home_apps_matrix else None)

        typed = work / "typed"
        reader = r"""
import os
from pathlib import Path
import signal
import sys
import tty

def repaint(*args):
    global alternate
    alternate = not alternate
    os.write(1, b"\x1b]11;#325a7a\x1b\\\x1b[?1000;1006h" if alternate else b"\x1b]111\x1b\\\x1b[?1000;1006l")

print(sys.argv[2], flush=True)
tty.setraw(0)
base = Path(sys.argv[1])
alternate = False
signal.signal(signal.SIGUSR1, repaint)
base.with_suffix(".pid").write_text(str(os.getpid()))
with base.open("wb", buffering=0) as keys, base.with_suffix(".mouse").open("wb", buffering=0) as mouse:
    while True:
        byte = os.read(0, 1)
        if not byte:
            break
        (mouse if alternate else keys).write(byte)
"""
        foot = stack.enter_context(process(["foot", "-a", "org.mainline.MobileFixture", "-T", "Mobile fixture",
                                             "python3", "-c", reader, typed, "External client running"],
                                            env, result / "foot.log"))
        wait_for(typed.exists, "external PTY", session)
        window = wait_for(lambda: next(iter(windows()), None), "external toplevel", session)
        assert window["app"] == "org.mainline.MobileFixture" and window["maximized"], window
        subprocess.run([control, "window", str(window["id"]), "fullscreen"], env=env, check=True, timeout=3)
        # The dock overlays the full-size app. In fullscreen a bottom-edge tap reveals it temporarily.
        bar_y = height - 52
        home_key = (width // 2 - 56, bar_y)
        apps_key = (width // 2 + 56, bar_y)
        icon = (width // 2, bar_y)
        def dock_over_application(name, *, visible):
            if not screenshot(name, "External client running"):
                return False
            with Image.open(result / f"{name}.png") as image:
                y = round(bar_y * image.height / height)
                gutter = image.getpixel((6, y))[:3]
                center = image.getpixel((image.width // 2, y))[:3]
                return max(gutter) < 90 and (max(center) > 100 if visible else center == gutter)

        wait_for(lambda: dock_over_application("external-fullscreen", visible=False), "fullscreen with a hidden dock", session)
        native_box = wait_for(lambda: (rect := windows()[0]["rect"])["height"] == height and rect,
                              "fullscreen client has the full output geometry", session)
        assert native_box == {"x": 0, "y": 0, "width": width, "height": height}, native_box

        def reveal_dock():
            click(width // 2, height - 2)
            wait_for(lambda: dock_over_application("external-dock-revealed", visible=True),
                     "bottom edge reveals the dock over the external app", session)

        reveal_dock()
        def surface_samples(name):
            screenshot(name)
            with Image.open(result / f"{name}.png") as image:
                body = (round((icon[0]+23)*image.width/width), round((bar_y+18)*image.height/height))
                outside = (12, body[1])
                return {"dock": image.getpixel(body)[:3], "application": image.getpixel(outside)[:3]}

        dark_samples = surface_samples("external-dock-dark")
        painter_pid = int(typed.with_suffix(".pid").read_text())
        os.kill(painter_pid, signal.SIGUSR1)
        def painted_backdrop():
            samples = surface_samples("external-dock-blue")
            return samples if samples["application"] == (50, 90, 122) and samples["dock"] != dark_samples["dock"] else None
        blue_samples = wait_for(painted_backdrop, "live external backdrop transmitted through the dock", session)
        click(12, bar_y+18)
        wait_for(lambda: b"\x1b[<0;" in typed.with_suffix(".mouse").read_bytes(),
                 "click outside the painted dock reaches Foot", session)
        os.kill(painter_pid, signal.SIGUSR1)
        wait_for(lambda: surface_samples("external-dock-restored")["application"] == dark_samples["application"],
                 "the app restored its background", session)
        time.sleep(1.7)
        assert sensor_reads(axis, .8) == 0, "covered shell still sampled IIO"

        def resume():
            from gi.repository import Atspi, GLib

            def focus_control():
                try:
                    def named(parent, name):
                        if parent is None:
                            return None
                        parent.clear_cache()
                        return next((child for i in range(parent.get_child_count())
                                     if (child := parent.get_child_at_index(i)) and child.get_name() == name), None)

                    app = named(Atspi.get_desktop(0), "Mainline Shell")
                    button = named(named(app, "Windows"), "Focus: Mobile fixture")
                    if button is None:
                        return None
                    area = button.get_extents(Atspi.CoordType.WINDOW)
                    # The window's card in the overview carousel. An older card peeks in at the left edge, where
                    # touches belong to the Back gesture: the wheel brings it to the middle first.
                    if area.height >= 48 and area.width >= 48 and 0 < area.x and area.x + area.width < width:
                        return area
                    if area.width > 0 and area.x <= 0:
                        move(width // 2, area.y + area.height // 2)
                        pointer.send("scroll 10")
                        time.sleep(.3)
                except GLib.Error:
                    return None

            os.kill(renderer(), signal.SIGRTMIN + 1)
            area = wait_for(focus_control, "real running-window focus control", session)
            screenshot("windows-resume")
            click(area.x + area.width // 2, area.y + area.height // 2)
            wait_for(lambda: screenshot("external-resumed", "External client running"),
                     "window activation", session)
            assert windows()[0]["id"] == window["id"] and windows()[0]["fullscreen"]

        def shell_frame(name):
            from gi.repository import Atspi, GLib
            try:
                desktop = Atspi.get_desktop(0)
                app = next((child for i in range(desktop.get_child_count())
                            if (child := desktop.get_child_at_index(i)) and child.get_name() == "Mainline Shell"), None)
                if app is None:
                    return None
                app.clear_cache()
                frame = app.get_child_at_index(0)
                frame.clear_cache()
                return frame if frame.get_name() == name else None
            except GLib.Error:
                return None

        def shell_control(frame_name, name):
            from gi.repository import Atspi, GLib
            frame = shell_frame(frame_name)
            try:
                for i in range(frame.get_child_count() if frame else 0):
                    child = frame.get_child_at_index(i)
                    if child and child.get_name() == name and child.get_role() != Atspi.Role.FRAME:
                        area = child.get_extents(Atspi.CoordType.WINDOW)
                        if area.width > 1 and area.height > 1:
                            return area
            except GLib.Error:
                return None
            return None

        # The bar's two keys open their pages over the application; its icon returns to it.
        for point, name, text in ((home_key, "home", "Favorites"), (apps_key, "apps", "Search applications")):
            reveal_dock()
            click(*point)
            wait_for(lambda: screenshot(f"external-{name}", text), f"{name} from fullscreen", session)
            click(*icon)
            wait_for(lambda: screenshot(f"external-{name}-returned", "External client running"),
                     f"the application's icon returns from {name}", session)
            assert windows()[0]["id"] == window["id"] and windows()[0]["fullscreen"]

        # The Panel has no key in the bar: Home's status readings are its key (and the top edge its gesture).
        reveal_dock()
        click(*home_key)
        status = wait_for(lambda: shell_control("Home", "Panel"), "the status row's Panel key", session)
        click(status.x + status.width // 2, status.y + status.height // 2)
        # The shade's Controls/Notifications pill is glass in Maximum: its iridescent rims defeat OCR of the
        # words, so the Panel is proven by its accessible controls and the frame is kept as evidence.
        wait_for(lambda: shell_control("Panel", "Notifications") or shell_control("Panel", "Controls"),
                 "Panel from Home's status row", session)
        screenshot("external-panel")
        resume()

        # A hold on the application's icon stands its windows above the icon; a card returns to its window.
        reveal_dock()
        move(*icon)
        pointer.send("press")
        card = wait_for(lambda: shell_control("Home", "Focus: Mobile fixture"), "the held icon's window card", session)
        pointer.send("release")
        assert abs(card.x + (card.width + 58) // 2 - icon[0]) <= 4 and card.y + card.height <= bar_y - 32, (
            "the cards stand above their icon", (card.x, card.y, card.width, card.height))
        assert shell_control("Home", "Close: Mobile fixture"), "a card carries its Close key"
        screenshot("external-held-windows")
        with Image.open(result / "external-held-windows.png") as image:
            # the application still shows around the cards, under a light shade
            assert max(image.getpixel((image.width // 4, image.height // 3))[:3]) < 90, "application behind the cards"
        click(card.x + card.width // 2, card.y + card.height // 2)
        wait_for(lambda: shell_control("Home", "Focus: Mobile fixture") is None, "the cards leave", session)
        wait_for(lambda: screenshot("external-held-returned", "External client running"), "a card's window", session)
        assert windows()[0]["rect"]["height"] == height, windows()[0]

        # A swipe up from the bar lifts the window overview out of it.
        reveal_dock()
        move(*home_key)
        pointer.send("press")
        for step in range(1, 13):
            move(home_key[0], bar_y - 8 * step)
            time.sleep(.04)
        pointer.send("release")
        wait_for(lambda: shell_control("Windows", "Clear all"), "upward swipe from the bar", session)
        screenshot("external-swipe")
        wait_for(lambda: sensor_reads(axis, .3), "visible shell resumed IIO", session)
        resume()

        action(b"keyboard-toggle")
        def keyboard_visible(name="keyboard"):
            screenshot(name)
            with Image.open(result / f"{name}.png") as image:
                # The known dark terminal remains behind the light keyboard.
                x, y = image.width // 4, round(image.height * .76)
                return min(image.getpixel((x, y))[:3]) > 120
        wait_for(keyboard_visible, "system keyboard", session)
        # The app gives up only the keyboard's bottom-anchored height.
        keys = wait_for(lambda: height - windows()[0]["rect"]["height"] or None, "room made for the keys", session)
        assert 250 <= keys <= 330, keys
        # Five rows of one height, as the Recovery's: the letters' first row is the second, the layout key
        # begins the fifth.
        row = keys / 5
        letters, layout_key = round(height - keys + 1.5 * row), (29, round(height - .5 * row))
        click(45, letters)
        data = wait_for(lambda: typed.read_bytes(), "phone OSK key in external PTY", session)
        assert data.isalpha(), data
        click(*layout_key)
        wait_for(lambda: screenshot("keyboard-uk-selected", "UK", segmentation=11),
                 "Ukrainian keyboard drawn", session)
        click(15, letters)
        ukrainian = data + "й".encode()
        wait_for(lambda: typed.read_bytes() == ukrainian, "Ukrainian key after selecting UK", session)
        action(b"keyboard-toggle")
        wait_for(lambda: not keyboard_visible("keyboard-hidden"), "system keyboard hidden", session)
        action(b"keyboard-toggle")
        wait_for(lambda: keyboard_visible("keyboard-reopened-uk"), "keyboard reopened in the same window", session)
        click(15, letters)
        layout_persisted = ukrainian + "й".encode()
        wait_for(lambda: typed.read_bytes() == layout_persisted, "Ukrainian key after reopening", session)
        click(*layout_key)
        wait_for(lambda: screenshot("keyboard-en-selected", "EN", segmentation=11),
                 "English keyboard drawn", session)
        action(b"keyboard-toggle")
        wait_for(lambda: not keyboard_visible("keyboard-closed-in-en"), "system keyboard hidden in EN", session)

        alternate_typed = work / "alternate-typed"
        alternate = stack.enter_context(process(
            ["foot", "-a", "org.mainline.MobileAlternate", "-T", "Mobile alternate",
             "python3", "-c", reader, alternate_typed, "Alternate client running"],
            env, result / "alternate-foot.log"))
        wait_for(alternate_typed.exists, "alternate PTY", session)
        wait_for(lambda: screenshot("alternate-foreground", "Alternate client running"),
                 "new window above the fullscreen client", session)
        assert [w["app"] for w in windows() if w["focused"]] == ["org.mainline.MobileAlternate"]
        action(b"keyboard-toggle")
        wait_for(lambda: keyboard_visible("alternate-keyboard"), "alternate keyboard", session)
        click(45, letters)
        alternate_key = wait_for(lambda: alternate_typed.read_bytes(), "OSK input in alternate PTY", session)
        assert alternate_key.isalpha(), alternate_key
        assert typed.read_bytes() == layout_persisted, (layout_persisted, typed.read_bytes())
        resume()
        alternate.terminate()
        alternate.wait(timeout=4)
        wait_for(lambda: len(windows()) == 1, "alternate window closed", session)

        os.kill(first_renderer, signal.SIGTERM)
        replacement = wait_for(lambda: renderer() if renderer() not in (first_renderer, None) else None,
                               "replacement mobile renderer", session)
        assert foot.poll() is None and windows()[0]["id"] == window["id"]
        wait_for(lambda: dock_over_application("external-after-restart", visible=False),
                 "fullscreen dock starts hidden after renderer restart", session)
        reveal_dock()
        assert windows()[0]["rect"]["height"] == height, windows()[0]

        action(b"logout")
        assert session.wait(timeout=12) == 0
        assert not display.parent.exists(), "nested mobile runtime remained after logout"
        return {"geometry": [width, height], "scale": head["scale"], "output": head["name"],
                "rotation": head["transform"], "renderer": first_renderer, "replacement": replacement,
                "initial_output_before_session_start": initial,
                "landscape_panel": landscape_panel, "home_apps": home_apps,
                "pages": ["home", "apps", "panel", "windows"],
                "bar": {"fullscreen_edge_reveal": True, "app_height": native_box["height"], "keys": keys, "held_windows": True,
                        "background_samples": {"dark": dark_samples, "blue": blue_samples}, "outside_click": True},
                "external_swipe": True, "external_osk": data.decode(),
                "fullscreen_and_window_id_preserved": True, "keyboard_layout_persisted": True, "alternate_visible_and_typed": alternate_key.decode(),
                "iio": {"visible": "reads", "covered": "paused", "returned": "reads"}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True, help="staged prefix, e.g. /tmp/stage/usr")
    parser.add_argument("--desktop-control", type=Path, required=True, help="companion compositor query client")
    parser.add_argument("--results", type=Path, required=True)
    parser.add_argument("--home-apps-matrix", action="store_true", help="include five native Home and Apps viewport changes")
    parser.add_argument("--controls-fixture", action="store_true", help="exercise Wi-Fi, Bluetooth and a private audio sink")
    args = parser.parse_args()
    args.results.mkdir(parents=True, exist_ok=True)
    receipt = exercise(args.stage.resolve(), args.desktop_control.resolve(), args.results.resolve(),
                       args.home_apps_matrix, args.controls_fixture)
    (args.results / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps(receipt))


if __name__ == "__main__":
    main()
