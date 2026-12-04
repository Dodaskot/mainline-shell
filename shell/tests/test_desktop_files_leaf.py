#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the PC child pages of Files: the text editor, its dialogs, properties and the photo viewer.

Every check uses the real file helper and the private desktop: fixed 40 lp controls, a text
area across the window, AT-SPI text and caret, Save with its review hold, Save as through the
existing dialog, Discard edits, Permissions and a fitted photo, with no phone keyboard or arrows.
"""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import select
import subprocess
import time

from PIL import Image
from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for

OUTPUT = 'HEADLESS-1'
FILES = 'org.dodaskot.MainlineShell.Files'
PHONE = ('Backspace', 'Space', 'Enter', '↑', '↓', 'Volume', 'Keyboard')


def exercise(stage, out, gpu):
    import gi
    gi.require_version('Atspi', '2.0')
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ['XDG_RUNTIME_DIR'])
    home = runtime/'home'
    config = Path(os.environ['XDG_CONFIG_HOME'])
    (config/'mainline-shell').mkdir(mode=0o700, parents=True)
    (config/'mainline-shell/settings.json').write_text(json.dumps(
        {'language': 0, 'theme': 'daylight', 'animation': 5, 'effects': 2 if gpu else 1}))
    (config/'mainline-shell/desktop.json').write_text('{"panel_defaults":{"height":38,"dock_mode":"always"}}')
    (config/'user-dirs.dirs').write_text('XDG_DOCUMENTS_DIR="$HOME/Documents"\nXDG_PICTURES_DIR="$HOME/Pictures"\n')
    documents, pictures = home/'Documents', home/'Pictures'
    documents.mkdir(parents=True)
    pictures.mkdir(parents=True)
    notes = documents/'Notes.txt'
    notes.write_text('Mainline Shell\nDaylight design notes\n')
    copy = documents/'Copy.txt'
    Image.new('RGB', (640, 360), (60, 140, 220)).save(pictures/'Wide.png')
    lib = stage/'lib/mainline-shell'
    control = lib/'mainline-desktop-control'
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT='1',
               MAINLINE_SHELL_DESKTOP='1', MAINLINE_SHELL_GPU=str(lib/'glass_gpu') if gpu else '0',
               WLR_HEADLESS_OUTPUTS='1', GDK_BACKEND='wayland', GTK_USE_PORTAL='0',
               DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={runtime}/absent-system', XKB_DEFAULT_LAYOUT='us')
    env.pop('MAINLINE_SHELL_SESSION_PROFILE', None)
    subprocess.run(['gdbus', 'call', '--session', '--dest', 'org.a11y.Bus', '--object-path', '/org/a11y/bus',
                    '--method', 'org.freedesktop.DBus.Properties.Set', 'org.a11y.Status', 'IsEnabled', '<true>'],
                   env=env, capture_output=True, check=True, timeout=4)
    Atspi.init()
    registry = Atspi.get_desktop(0)
    receipt = {'stage': str(stage), 'gpu': gpu, 'geometry': {}, 'checks': {}}
    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib/'mainline-compositor', '--headless-test'], env, out/'compositor.log'))
        env['WAYLAND_DISPLAY'] = wait_for(lambda: next((p.name for p in runtime.glob('wayland-*') if p.is_socket()), None),
                                          'private Wayland', compositor)

        def run(*cmd): return subprocess.check_output(cmd, env=env, timeout=6)
        def state(): return json.loads(run(control, 'state'))
        def window(): return next((w for w in state()['windows'] if w['app'] == FILES and w['rect']['width']), None)
        def manage(action): return run(control, 'window', str(window()['id']), action)
        run('wlr-randr', '--output', OUTPUT, '--custom-mode', '2560x1440@60Hz', '--scale', '1.5')
        shell = stack.enter_context(process([lib/'native-session-start'], env, out/'chrome.log'))

        def chrome_painted():
            path = out/'desktop-ready.png'
            run('grim', '-o', OUTPUT, path)
            with Image.open(path) as frame:
                return max(frame.getpixel((frame.width//2, frame.height//2))[:3]) > 10
        wait_for(chrome_painted, 'native wallpaper', shell)
        run(control, 'focus-output', OUTPUT)
        files = stack.enter_context(process([stage/'bin/mainline-shell', '--desktop-page', 'files'],
                                            dict(env, MAINLINE_SHELL_SIZE='1040x712'), out/'files.log'))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == 'ready'
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def find(name, role=None):
            while GLib.MainContext.default().iteration(False):
                pass

            def visit(node):
                if node is None:
                    return None
                try:
                    node.clear_cache()
                    if (node.get_name() == name and (role is None or node.get_role() == role)
                            and node.get_state_set().contains(Atspi.StateType.SHOWING)):
                        return node
                    for index in range(node.get_child_count()):
                        if result := visit(node.get_child_at_index(index)):
                            return result
                except GLib.Error:
                    return None
            try:
                for index in range(registry.get_child_count()):
                    app = registry.get_child_at_index(index)
                    if app and app.get_process_id() == files.pid:
                        if result := visit(app):
                            return result
            except GLib.Error:
                return None

        def send(token):
            keyboard.stdin.write(token+'\n')
            keyboard.stdin.flush()
            assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == 'ok'

        def key(code, mods=0, hold=0):
            if mods:
                send(f'm {mods} 0')
            send(f'k {code} 1')
            if hold:
                time.sleep(hold)
            send(f'k {code} 0')
            if mods:
                send('m 0 0')

        def move(x, y):
            rect = state()['outputs'][0]['rect']
            pointer.send(f'move {x} {y} {rect["width"]} {rect["height"]}')

        def node(name, role=None):
            return wait_for(lambda: find(name, role), name, files)

        def centre(name, role=None):
            box = node(name, role).get_extents(Atspi.CoordType.WINDOW)
            rect = window()['rect']
            assert box.width > 0 and box.height > 0, (name, box)
            return rect['x']+box.x+box.width//2, rect['y']+box.y+box.height//2

        def click(name, role=None, double=False):
            move(*centre(name, role))
            time.sleep(.1)
            for _ in range(2 if double else 1):
                pointer.send('press')
                pointer.send('release')
                time.sleep(.06)

        def hold(name, seconds):
            move(*centre(name))
            time.sleep(.12)
            pointer.send('press')
            time.sleep(seconds)
            pointer.send('release')

        def page(title):
            return node(title, Atspi.Role.FRAME)

        def box(name, role=None):
            area = node(name, role).get_extents(Atspi.CoordType.WINDOW)
            return dict(x=area.x, y=area.y, width=area.width, height=area.height)

        def no_phone_controls(where):
            found = [label for label in PHONE if find(label)]
            assert not found, (where, found)

        def capture(tag):
            run('grim', '-o', OUTPUT, out/f'{tag}.png')

        def save():
            (out/'receipt.json').write_text(json.dumps(receipt, indent=2)+'\n')

        try:
            wait_for(lambda: window() and window()['focused'], 'Files focused', files)
            node('Actions for Documents')
            click('Documents', double=True)
            node('Actions for Notes.txt')
            click('Notes.txt', double=True)
            page('Text file')
            text = node('Text', Atspi.Role.ENTRY)
            rect = window()['rect']
            viewer = box('Text', Atspi.Role.ENTRY)
            assert viewer['width'] >= rect['width']-40, (viewer, rect)
            assert not text.get_state_set().contains(Atspi.StateType.EDITABLE)
            assert Atspi.Text.get_text(text, 0, -1) == notes.read_text()
            assert box('Edit text')['height'] == 40
            no_phone_controls('viewer')
            capture('viewer')
            receipt['geometry']['viewer'] = {'window': rect, 'text': viewer, 'edit': box('Edit text')}
            receipt['checks']['viewer_spans_window_without_phone_controls'] = True

            click('Edit text')
            page('Edit text')
            text = node('Text', Atspi.Role.ENTRY)
            assert text.get_state_set().contains(Atspi.StateType.EDITABLE)
            assert Atspi.Text.set_caret_offset(text, len('Mainline Shell'))
            wait_for(lambda: Atspi.Text.get_caret_offset(text) == len('Mainline Shell'), 'caret placed by AT-SPI', files)
            for code in (57, 30, 48):  # " ab"
                key(code)
            wait_for(lambda: Atspi.Text.get_text(text, 0, -1).startswith('Mainline Shell ab\n'), 'typed text', files)
            assert Atspi.Text.get_caret_offset(text) == len('Mainline Shell ab')
            for label in ('Save', 'Save as', 'Back', 'Find in document'):
                assert box(label)['height'] == 40, label
            floating = {label: box(label) for label in ('Save', 'Save as', 'Text')}
            no_phone_controls('editor')
            capture('editor')
            receipt['checks']['caret_text_and_typing_through_atspi'] = True

            key(31, mods=4)  # Ctrl+S
            page('Save text')
            assert box('Hold 1 second to confirm')['height'] == 40
            hold('Hold 1 second to confirm', .5)
            assert notes.read_text() == 'Mainline Shell\nDaylight design notes\n'
            hold('Hold 1 second to confirm', 1.2)
            wait_for(lambda: notes.read_text() == 'Mainline Shell ab\nDaylight design notes\n', 'saved text', files)
            page('Text file')
            receipt['checks']['ctrl_s_reviews_and_saves_with_hold'] = True

            click('Edit text')
            page('Edit text')
            key(30)
            key(1)  # Escape
            page('Discard edits?')
            capture('discard')
            key(1)
            page('Edit text')
            key(1)
            page('Discard edits?')
            hold('Hold 1 second to discard', 1.2)
            node('Actions for Notes.txt')
            assert notes.read_text() == 'Mainline Shell ab\nDaylight design notes\n'
            receipt['checks']['escape_discard_dialog_keeps_file'] = True

            click('Notes.txt', double=True)
            page('Text file')
            click('Edit text')
            page('Edit text')
            click('Save as')
            page('Save as')
            field = node('NEW PATH', Atspi.Role.ENTRY)
            assert Atspi.Text.get_text(field, 0, -1) == '/Documents/Notes.txt'
            assert box('NEW PATH', Atspi.Role.ENTRY)['height'] == 40
            capture('save-as')
            key(28)
            page('Save as')
            hold('Hold 1 second to confirm', 1.2)
            page('Not completed')
            assert node('Back to files')
            capture('save-as-exists')
            click('Back to files')
            page('Edit text')
            click('Save as')
            field = node('NEW PATH', Atspi.Role.ENTRY)
            assert Atspi.EditableText.set_text_contents(field, '/Documents/Copy.txt')
            key(28)
            hold('Hold 1 second to confirm', 1.2)
            wait_for(lambda: copy.is_file() and copy.read_text() == notes.read_text(), 'Save as copy', files)
            receipt['checks']['save_as_refuses_existing_and_writes_new'] = True

            manage('maximize')
            output = state()['outputs'][0]['rect']
            wait_for(lambda: window()['maximized'] and window()['rect']['width'] == output['width'], 'maximized', files)
            wait_for(lambda: box('Text', Atspi.Role.ENTRY)['width'] >= output['width']-40, 'text reflows', files)
            maximized = {label: box(label) for label in ('Text',)}
            click('Edit text')
            page('Edit text')
            for label in ('Save', 'Save as'):
                assert box(label)['width'] == floating[label]['width'] and box(label)['height'] == 40, label
            assert box('Save as')['x'] + box('Save as')['width'] >= output['width']-20
            capture('editor-maximized')
            receipt['geometry']['maximized'] = {'output': output, 'text': maximized['Text'], 'save_as': box('Save as')}
            receipt['checks']['controls_keep_size_and_text_grows_on_maximize'] = True
            key(1)
            page('Text file')
            key(1)
            node('Actions for Notes.txt')

            # Back from the reader lists the folder again; a menu opened before that listing
            # arrives is closed by it. Wait for the refreshed rows, then open the entry's menu.
            node('Actions for Copy.txt')
            time.sleep(1.5)
            for attempt in range(3):
                click('Actions for Notes.txt')
                try:
                    move(*centre('Properties'))
                    break
                except RuntimeError:
                    capture(f'entry-menu-{attempt}')
            time.sleep(.1)
            pointer.send('press')
            pointer.send('release')
            page('Properties')
            for label in ('Rename', 'Permissions', 'Delete', 'Back'):
                assert box(label)['height'] == 40, label
            no_phone_controls('properties')
            capture('properties')
            click('Permissions')
            page('Permissions')
            assert box('NEW MODE / OCTAL', Atspi.Role.ENTRY)['height'] == 40
            capture('permissions')
            key(1)
            page('Properties')
            receipt['checks']['properties_and_permissions_dialog'] = True
            manage('maximize')
            wait_for(lambda: not window()['maximized'], 'restored', files)
            key(1)
            node('Actions for Notes.txt')
            wait_for(lambda: node('Photos').get_extents(Atspi.CoordType.WINDOW).width > 0, 'sidebar laid out', files)
            click('Photos')
            node('Actions for Wide.png')
            click('Wide.png', double=True)
            node('Set as background')
            for label in ('Zoom in', 'Zoom out', 'Next', 'Back'):
                assert box(label)['height'] == 40, label
            capture('photo')
            receipt['checks']['photo_viewer_controls'] = True
        finally:
            save()


if __name__ == '__main__':
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stage', type=Path, required=True)
    parser.add_argument('--artifacts', type=Path, required=True)
    parser.add_argument('--gpu', action='store_true')
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.gpu)
    print('PASS desktop Files editor, dialogs, properties and photo on fixed logical units')
