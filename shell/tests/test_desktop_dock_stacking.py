#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise painted dock stacking and real pointer/keyboard delivery on two outputs."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import select
import subprocess
import sys

from PIL import Image

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


LEFT, RIGHT = 'HEADLESS-2', 'HEADLESS-1'
LARGE_WIDTH, LARGE_HEIGHT = 2560, 1440
NARROW_WIDTH, NARROW_HEIGHT = 720, 1280
TOP_GAP = 4  # the top panel floats this far below the output edge and counts it in its reserve (desktop_chrome.TOP_GAP)
PANEL = 38
TOP = PANEL + TOP_GAP
DOCK_GAP = 10
WINDOWS = 'Windows (Super+Tab)'
APPS = 'Apps'
COLOURS = {'Overlap test': (52, 126, 91), 'Neighbor test': (95, 74, 141)}
X11_COLOUR = (242, 95, 142)


def client(title):
    import gi
    gi.require_version('Gtk', '3.0')
    gi.require_version('Gdk', '3.0')
    from gi.repository import Gdk, Gtk

    window = Gtk.Window(title=title)
    window.set_default_size(448, 320)
    content = Gtk.DrawingArea()
    content.add_events(Gdk.EventMask.BUTTON_PRESS_MASK)

    def paint(_widget, cairo):
        cairo.set_source_rgb(*(channel / 255 for channel in COLOURS[title]))
        cairo.paint()
        return False

    def press(_widget, event):
        print(json.dumps({'press': [round(event.x), round(event.y)]}), flush=True)
        if event.button == 1 and event.x < 32 and event.y < 32:
            window.begin_move_drag(event.button, int(event.x_root), int(event.y_root), event.time)
        return False

    def key(_widget, event):
        print(json.dumps({'key': Gdk.keyval_name(event.keyval)}), flush=True)
        return False

    content.connect('draw', paint)
    content.connect('button-press-event', press)
    window.connect('key-press-event', key)
    window.add(content)
    window.show_all()
    Gtk.main()


def exercise(stage, out, auto_hide):
    import gi
    gi.require_version('Atspi', '2.0')
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ['XDG_RUNTIME_DIR'])
    settings = Path(os.environ['XDG_CONFIG_HOME']) / 'mainline-shell'
    settings.mkdir(parents=True, mode=0o700)
    (settings / 'settings.json').write_text('{"theme":"daylight","language":0,"animation":"off"}')
    panel = {'height': PANEL}
    if not auto_hide:
        panel['dock_mode'] = 'always'
    (settings / 'desktop.json').write_text(json.dumps({'panel_defaults': panel}))
    lib = stage / 'lib/mainline-shell'
    control = lib / 'mainline-desktop-control'
    client_source = Path(__file__).with_name('xwayland-geometry-client.c')
    xpopup_binary = runtime / 'xwayland-geometry-client'
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', client_source, '-lX11',
                    '-o', xpopup_binary], check=True)
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT='1', MAINLINE_SHELL_DESKTOP='1',
               MAINLINE_SHELL_XWAYLAND='1', MAINLINE_TRACE_INPUT='1',
               WLR_HEADLESS_OUTPUTS='2', GDK_BACKEND='wayland', GTK_USE_PORTAL='0',
               DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={runtime}/absent-system')
    env.pop('MAINLINE_SHELL_SESSION_PROFILE', None)
    subprocess.run(['gdbus', 'call', '--session', '--dest', 'org.a11y.Bus', '--object-path', '/org/a11y/bus',
                    '--method', 'org.freedesktop.DBus.Properties.Set', 'org.a11y.Status', 'IsEnabled', '<true>'],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    registry = Atspi.get_desktop(0)

    def nodes(parent):
        if parent is None:
            return
        try:
            parent.clear_cache()
            yield parent
            for index in range(parent.get_child_count()):
                yield from nodes(parent.get_child_at_index(index))
        except GLib.Error:
            return

    def visible(name, role):
        while GLib.MainContext.default().iteration(False):
            pass
        for node in nodes(registry):
            try:
                if node.get_name() == name and node.get_role() == role and node.get_state_set().contains(Atspi.StateType.SHOWING):
                    yield node
            except GLib.Error:
                continue

    def control_box(node):
        button = node.get_extents(Atspi.CoordType.WINDOW)
        window = node.get_parent()
        while window and window.get_role() not in (Atspi.Role.FRAME, Atspi.Role.WINDOW):
            window = window.get_parent()
        frame = window.get_extents(Atspi.CoordType.WINDOW)
        return frame.width, frame.height, button.x, button.y, button.width, button.height

    with ExitStack() as stack:
        discovery = runtime / 'xwayland-env'
        launcher = runtime / 'discover-xwayland'
        launcher.write_text('#!/bin/sh\nset -eu\nprintf "%s\\n" "$DISPLAY" "$XAUTHORITY" > "$1"\nexec sleep 120\n')
        launcher.chmod(0o700)
        command = [lib / 'mainline-compositor', '--headless-test', '--', launcher, discovery]
        compositor = stack.enter_context(process(command, env, out / 'compositor.log'))
        env['WAYLAND_DISPLAY'] = wait_for(lambda: next((path.name for path in runtime.glob('wayland-*')
                                                        if path.is_socket()), None), 'private Wayland', compositor)
        os.environ['WAYLAND_DISPLAY'] = env['WAYLAND_DISPLAY']
        wait_for(lambda: discovery.exists() and discovery.stat().st_size, 'private Xwayland', compositor)
        display, authority = discovery.read_text().splitlines()
        assert Path(authority).parent == runtime
        env.update(DISPLAY=display, XAUTHORITY=authority)

        def run(*cmd):
            return subprocess.check_output(cmd, env=env, timeout=6)

        def state():
            return json.loads(run(control, 'state'))

        def window(title):
            return next((row for row in state()['windows'] if row['title'] == title), None)

        def manage(title, action):
            run(control, 'window', str(window(title)['id']), action)

        def snapshot(output, label):
            file = out / (label + '.png')
            run('grim', '-s', '1', '-o', output, file)
            with Image.open(file) as image:
                return image.convert('RGB')

        run('wlr-randr', '--output', LEFT, '--custom-mode', '2560x1440@60Hz', '--pos', '0,0',
            '--output', RIGHT, '--custom-mode', '1080x1920@60Hz', '--scale', '1.5', '--pos', '2560,0')
        chrome = stack.enter_context(process([sys.executable, '-B', lib / 'desktop_chrome.py'], env, out / 'chrome.log'))
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == 'ready'

        def move(point):
            pointer.send(f'move {point[0]} {point[1]} {LARGE_WIDTH+NARROW_WIDTH} {LARGE_HEIGHT}')

        def click(point):
            move(point)
            pointer.send('press')
            pointer.send('release')

        def keyboard_key(code):
            for value in (1, 0):
                keyboard.stdin.write(f'k {code} {value}\n')
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == 'ok'

        def bounds_on_output(name, output):
            for node in visible(name, Atspi.Role.PUSH_BUTTON):
                app = node.get_application()
                if app and app.get_name() == f'Mainline Shell panel — {output}':
                    return control_box(node)
            return None

        def dock_point(name, output):
            fw, fh, x, y, width, height = wait_for(lambda: bounds_on_output(name, output),
                                                   f'dock control {name} on {output}', chrome)
            width_out, height_out = (LARGE_WIDTH, LARGE_HEIGHT) if output == LEFT else (NARROW_WIDTH, NARROW_HEIGHT)
            origin_x = 0 if output == LEFT else LARGE_WIDTH
            # The fixed dock floats DOCK_GAP above the output edge.
            return (origin_x + (width_out-fw)//2 + x + width//2, height_out-DOCK_GAP-fh+y+height//2), fh+DOCK_GAP

        def local(point, output):
            return (point[0] - (LARGE_WIDTH if output == RIGHT else 0), point[1])

        def loaded_popup():
            return next(visible('Window overview', Atspi.Role.FRAME), None)

        def loaded_launcher():
            return next(visible('Applications', Atspi.Role.FRAME), None)

        def read_events(log):
            return [json.loads(line) for line in log.read_text().splitlines() if line.startswith('{')]

        def expect_input(log, delivered, text):
            return wait_for(lambda: any(delivered(event) for event in read_events(log)), text, compositor)

        def focused_key(log, code, name):
            expect_before = sum(event.get('key') == name for event in read_events(log))
            keyboard_key(code)
            wait_for(lambda: sum(event.get('key') == name for event in read_events(log)) > expect_before,
                     f'actual key {name} reaches {log.name}', compositor)

        titles = {'Overlap test': LEFT, 'Neighbor test': RIGHT}
        logs = {}
        for title, output in reversed(list(titles.items())):
            run(control, 'focus-output', output)
            logs[title] = out / (title.split()[0].lower() + '.log')
            stack.enter_context(process([sys.executable, '-B', __file__, '--client', title], env, logs[title]))
            wait_for(lambda: (entry := window(title)) and entry['focused'] and entry['output'] == output, title, compositor)

        search, dock_height = dock_point(APPS, LEFT)
        overlap = 'Overlap test'
        neighbor = 'Neighbor test'
        starting = window(overlap)['rect']
        source = (starting['x']+16, starting['y']+54)
        body_target = (search[0]-140, LARGE_HEIGHT-164)
        move(source)
        pointer.send('press')
        expect_input(logs[overlap], lambda event: 'press' in event, 'client receives drag press')
        move((body_target[0]+16, body_target[1]+54))
        pointer.send('release')
        moved = wait_for(lambda: (entry := window(overlap)) and abs(entry['rect']['x']-body_target[0]) <= 4 and
                         abs(entry['rect']['y']-body_target[1]) <= 4 and entry, 'floating client dragged over the dock', compositor)
        search, dock_height = dock_point(APPS, LEFT)
        left_dock, _ = dock_point(WINDOWS, LEFT)
        right_dock, _ = dock_point(WINDOWS, RIGHT)
        box = moved['rect']
        assert box['x'] < search[0] < box['x']+box['width'] and box['y'] < search[1] < box['y']+box['height'], (search, box)
        assert left_dock[0] > box['x']+box['width'], (left_dock, box)
        before = snapshot(LEFT, '01-floating-overlap')
        overlap_pixel = before.getpixel(search)
        old_events = len(read_events(logs[overlap]))
        assert overlap_pixel != COLOURS[overlap], (search, box, overlap_pixel)
        move(search)
        wait_for(lambda: next(visible('Dock tooltip', Atspi.Role.FRAME), None),
                 'pointer hover shows the dock tooltip', chrome)
        snapshot(LEFT, '01-dock-tooltip')
        click(search)
        wait_for(loaded_launcher, 'dock launcher above a floating client receives pointer', chrome)
        delivered = any('press' in event for event in read_events(logs[overlap])[old_events:])
        report = {'floating': moved, 'covered_search_xy': search, 'covered_pixel': overlap_pixel,
                  'covered_click_to_client': delivered, 'visible_left_dock_xy': left_dock, 'visible_right_dock_xy': right_dock}
        assert not delivered, report
        snapshot(LEFT, '02-launcher-above-floating')
        keyboard_key(1)
        wait_for(lambda: not loaded_launcher(), 'Escape dismisses the launcher', chrome)

        move(left_dock)
        focused_key(logs[overlap], 30, 'a')
        click(left_dock)
        wait_for(loaded_popup, 'click on exposed dock opens overview', chrome)
        snapshot(LEFT, '03-overview-from-visible-dock')
        neighbor_rect = window(neighbor)['rect']
        neighbor_body = (neighbor_rect['x']+neighbor_rect['width']//2, neighbor_rect['y']+128)
        click(neighbor_body)
        expect_input(logs[neighbor], lambda event: 'press' in event, 'outside click reaches the unrelated window')
        wait_for(lambda: not loaded_popup() and window(neighbor)['focused'], 'popup dismisses and unrelated window gets focus', chrome)
        focused_key(logs[neighbor], 48, 'b')
        click(right_dock)
        wait_for(loaded_popup, 'overview reopens from the other dock', chrome)
        snapshot(RIGHT, '04-overview-on-neighbor')
        keyboard_key(1)
        wait_for(lambda: not loaded_popup(), 'Escape dismisses the reopened overview', chrome)
        focused_key(logs[neighbor], 46, 'c')

        manage(overlap, 'focus')
        manage(overlap, 'maximize')
        expected = {'x': 0, 'y': TOP, 'width': LARGE_WIDTH, 'height': LARGE_HEIGHT-TOP}
        try:
            maximized = wait_for(lambda: entry if (entry := window(overlap))['maximized'] and entry['rect'] == expected else None,
                                 'maximized client fills the output below the top bar', compositor)
        except RuntimeError as error:
            raise AssertionError((expected, window(overlap))) from error
        expanded = snapshot(LEFT, '05-maximized-workarea')
        for side in (12, LARGE_WIDTH-12):
            assert expanded.getpixel((side,left_dock[1])) == COLOURS[overlap]
            assert expanded.getpixel((side,LARGE_HEIGHT-2)) == COLOURS[overlap]
        assert expanded.getpixel(left_dock) != COLOURS[overlap]
        click(left_dock)
        wait_for(loaded_popup, 'visible dock button remains clickable over a maximized client', chrome)
        keyboard_key(1)
        wait_for(lambda: not loaded_popup(), 'dismiss maximized overview', chrome)
        focused_key(logs[overlap], 32, 'd')

        neighbor_panel = snapshot(RIGHT, '06-neighbor-before-fullscreen').getpixel(local(right_dock, RIGHT))
        manage(overlap, 'fullscreen')
        fullscreen = wait_for(lambda: entry if (entry := window(overlap))['fullscreen'] and entry['rect'] == {
            'x': 0, 'y': 0, 'width': LARGE_WIDTH, 'height': LARGE_HEIGHT} else None, 'left fullscreen on its own output', compositor)
        def fullscreen_frame():
            image = snapshot(LEFT, '07-fullscreen-left')
            edges = ((18, 8), (12, LARGE_HEIGHT-2), (LARGE_WIDTH-12, LARGE_HEIGHT-2))
            if auto_hide:
                edges += (left_dock, search, (LARGE_WIDTH//2, LARGE_HEIGHT-2))
            if all(image.getpixel(point) == COLOURS[overlap] for point in edges):
                return image

        frame = wait_for(fullscreen_frame, 'fullscreen window painted to all output edges', compositor)

        def reveal():
            click((LARGE_WIDTH//2, LARGE_HEIGHT-2))
            wait_for(lambda: all(snapshot(LEFT, '07-fullscreen-with-revealed-dock').getpixel(point) != COLOURS[overlap]
                                 for point in (left_dock, search)), 'bottom edge reveals the dock', compositor)

        if auto_hide:
            reveal()
        else:
            assert all(frame.getpixel(point) != COLOURS[overlap] for point in (left_dock, search)), "fullscreen obscures the dock"
        press_count = len(read_events(logs[overlap]))
        click(search)
        wait_for(loaded_launcher, 'dock opens the launcher over fullscreen', chrome)
        launcher_frame = snapshot(LEFT, '07-fullscreen-with-launcher')
        if not auto_hide:
            assert launcher_frame.getpixel(left_dock) != COLOURS[overlap], 'launcher hides the dock'
        assert not any('press' in event for event in read_events(logs[overlap])[press_count:])
        keyboard_key(1)
        wait_for(lambda: not loaded_launcher(), 'dismiss fullscreen launcher', chrome)
        focused_key(logs[overlap], 33, 'f')
        if auto_hide:
            wait_for(fullscreen_frame, 'dock hides again when the launcher closes', compositor)
            reveal()
        click(left_dock)
        wait_for(loaded_popup, 'dock opens overview over fullscreen', chrome)
        keyboard_key(1)
        wait_for(lambda: not loaded_popup(), 'dismiss fullscreen overview', chrome)
        click((12, LARGE_HEIGHT-2))
        wait_for(lambda: any('press' in event for event in read_events(logs[overlap])[press_count:]),
                 'fullscreen window remains clickable beside the dock', compositor)
        second = snapshot(RIGHT, '07-neighbor-during-fullscreen')
        assert second.getpixel(local(right_dock, RIGHT)) == neighbor_panel
        click(right_dock)
        wait_for(loaded_popup, 'neighbor dock stays interactive during left fullscreen', chrome)
        snapshot(RIGHT, '08-neighbor-overview-during-fullscreen')
        keyboard_key(1)
        wait_for(lambda: not loaded_popup(), 'Escape dismisses the neighboring overview', chrome)
        manage(overlap, 'fullscreen')
        wait_for(lambda: (entry := window(overlap))['maximized'] and entry['rect'] == expected,
                 'fullscreen exit restores maximized workarea', compositor)

        popup_name = 'Dock parentless override QA'
        popup_x, popup_y = left_dock[0] - 290, LARGE_HEIGHT - 390
        xpopup_log = stack.enter_context((out / 'x11-client.log').open('w'))
        xpopup = stack.enter_context(subprocess.Popen([xpopup_binary, '--parentless-popup', str(popup_x), str(popup_y)],
                                     env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=xpopup_log, text=True))
        stack.callback(xpopup.terminate)
        assert select.select([xpopup.stdout], [], [], 4)[0], 'parentless X11 popup is mapped'
        info = json.loads(xpopup.stdout.readline())
        assert info == {'x': popup_x, 'y': popup_y, 'width': 480, 'height': 390,
                        'override_redirect': True, 'transient': False}, info
        assert not window(popup_name)

        sample = (left_dock[0]+45, LARGE_HEIGHT-dock_height-22)
        popup_frame = wait_for(lambda: image if (image := snapshot(LEFT, '09-x11-popup-and-dock')).getpixel(sample) == X11_COLOUR else None,
                               'parentless X11 popup paints above the maximized app', compositor)
        report['parentless_x11'] = {'sample': sample, 'paint': popup_frame.getpixel(sample),
                                    'dock_pixel': popup_frame.getpixel(left_dock), 'x11': info}
        (out / 'receipt.json').write_text(json.dumps(report, indent=2) + '\n')
        assert popup_frame.getpixel(left_dock) != X11_COLOUR, report['parentless_x11']
        click(left_dock)
        overlay = wait_for(loaded_popup, 'dock opens shell popup above the parentless X11 popup', chrome)
        overlay_size = overlay.get_extents(Atspi.CoordType.WINDOW)
        right_edge = (LARGE_WIDTH + overlay_size.width)//2
        intersection = (min(right_edge-22, popup_x+445), LARGE_HEIGHT-dock_height-32)
        assert intersection[0] > popup_x+10 and popup_frame.getpixel(intersection) == X11_COLOUR, intersection
        wait_for(lambda: snapshot(LEFT, '10-shell-popup-over-x11').getpixel(intersection) != X11_COLOUR,
                 'shell popup frame painted above parentless X11', compositor)
        keyboard_key(1)
        wait_for(lambda: not loaded_popup(), 'dismiss shell popup above X11', chrome)
        focused_key(logs[overlap], 18, 'e')

        report.update(maximized=maximized, fullscreen=fullscreen, fullscreen_neighbor_pixel=list(neighbor_panel),
                      visible_click_and_popup_reopen=True, unrelated_window_receives_input=True, focus_restored=True,
                      fullscreen_policy='fullscreen default' if auto_hide else 'always',
                      fullscreen_dock_visible=True, fullscreen_dock_input=True, edge_reveal=auto_hide,
                      shell_popup_above_x11=list(intersection))
        (out / 'receipt.json').write_text(json.dumps(report, indent=2) + '\n')
        print('PASS dock stacking, workarea, per-output fullscreen, popovers and actual client input')


if __name__ == '__main__':
    if sys.argv[1:2] == ['--client']:
        client(sys.argv[2])
        sys.exit()
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stage', type=Path, required=True)
    parser.add_argument('--artifacts', type=Path, required=True)
    parser.add_argument('--auto-hide', action='store_true', help='check the default fullscreen edge reveal')
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.auto_hide)
