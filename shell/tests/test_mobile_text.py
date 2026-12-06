#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the mobile editor with a real private file and compositor."""
import argparse
from contextlib import ExitStack
import csv
import io
import json
import os
from pathlib import Path
import re
import select
import subprocess
import tempfile
import time

import gi

gi.require_version("Atspi", "2.0")
from gi.repository import Atspi, GLib

from PIL import Image, ImageChops, ImageOps

from test_desktop_fractional_scale import ID, committed_buffers
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


BASE = 'First line\nNeedle Єнот with UTF-8\nLast line\n'
MATCH = 'Єнот'
REPLACEMENT = MATCH + '\n'


def run_editor(stage, result, cpu, link_properties=False, scale_transition=False, link_scale=False):
    with tempfile.TemporaryDirectory(prefix='ml-text.') as tmp, ExitStack() as stack:
        work = Path(tmp)
        env = os.environ.copy()
        for key in ('WAYLAND_DISPLAY', 'WAYLAND_SOCKET', 'DISPLAY', 'SWAYSOCK', 'DBUS_SESSION_BUS_ADDRESS'):
            env.pop(key, None)
        for key in ('HOME', 'XDG_RUNTIME_DIR', 'XDG_CONFIG_HOME', 'XDG_CACHE_HOME', 'XDG_DATA_HOME'):
            directory = work / ("run" if key == "XDG_RUNTIME_DIR" else key.lower())
            directory.mkdir(mode=0o700)
            env[key] = str(directory)
        env.update(MAINLINE_SHELL_LIBDIR=str(stage / 'lib/mainline-shell'), MAINLINE_SHELL_MOBILE_SCALE='2',
                   LANG='C.UTF-8', LC_ALL='C.UTF-8', GIO_USE_VFS='local', GDK_BACKEND='wayland',
                   DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={work}/absent-system', GTK_USE_PORTAL='0')
        if cpu:
            env['MAINLINE_SHELL_GPU'] = str(work / 'absent-gles')
        if scale_transition:
            env.update(WAYLAND_DEBUG='client', MAINLINE_SHELL_PROFILE='1')
        elif link_scale:
            env['MAINLINE_SHELL_PROFILE'] = '1'
        home = Path(env['HOME'])
        fixture = home / 'Notebook.txt'
        document_text = f'Needle {MATCH} with UTF-8\nLast line' if scale_transition else BASE
        fixture.write_text(document_text)
        link = home / ('Please open the message today.txt' if link_scale else 'Посилання на Notebook.txt')
        if link_properties or link_scale:
            link.symlink_to(fixture.name)
        folder = home / 'Drafts'
        folder.mkdir()
        duplicate = folder / 'Нотатка.txt'
        visited = home / 'PathCheck'
        visited.mkdir()
        marker = visited / 'Opened-from-path.txt'
        marker.write_text('The path form opened this directory.')
        settings = Path(env['XDG_CONFIG_HOME']) / 'mainline-shell'
        settings.mkdir(mode=0o700)
        (settings / 'settings.json').write_text(json.dumps({'theme': 'daylight', 'effects': 2, 'language': 0}))
        trace = result / 'session.log'
        session = stack.enter_context(process([stage / 'bin/mainline-shell-mobile', '--headless-test'], env, trace))
        if scale_transition:
            env.pop('WAYLAND_DEBUG')
        runtime = Path(env['XDG_RUNTIME_DIR'])
        display = wait_for(lambda: next((path for path in runtime.glob('ml-mobile.*/wayland-*') if path.is_socket()), None),
                           'private mobile Wayland display', session)
        env.update(XDG_RUNTIME_DIR=str(display.parent), WAYLAND_DISPLAY=display.name)
        state_dir = display.parent / 'mainline-shell'
        renderer = wait_for(lambda: int((state_dir / 'shell.pid').read_text()) if (state_dir / 'shell.pid').exists() else None,
                            'mobile renderer', session)
        prefix = b'DBUS_SESSION_BUS_ADDRESS='
        process_env = Path(f'/proc/{renderer}/environ').read_bytes().split(b'\0')
        address = next(value[len(prefix):] for value in process_env if value.startswith(prefix))
        os.environ.pop('AT_SPI_BUS_ADDRESS', None)
        os.environ['DBUS_SESSION_BUS_ADDRESS'] = os.fsdecode(address)
        Atspi.init()
        stack.callback(Atspi.exit)
        control = stage / 'lib/mainline-shell/mainline-desktop-control'
        modes = stage / 'lib/mainline-shell/mainline-shell-output-modes'

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=5)

        def state():
            return json.loads(run(control, 'state'))

        def frame(label):
            path = result / (label + '.png')
            run('grim', path)
            (result / (label + '.state.json')).write_text(json.dumps(state(), indent=2))
            return path

        def word(label, expected):
            path = frame(label)
            tsv = subprocess.check_output(['tesseract', path, 'stdout', '--psm', '11', 'tsv'], text=True,
                                          env=dict(env, OMP_THREAD_LIMIT='1'), stderr=subprocess.DEVNULL, timeout=10)
            rows = csv.DictReader(io.StringIO(tsv), delimiter='\t')
            hit = next((row for row in rows if row['text'].strip('.,:!?').casefold() == expected.casefold()), None)
            if hit is None:
                return None
            with Image.open(path) as image:
                rect = state()['outputs'][0]['rect']
                return tuple(round((int(hit[offset]) + int(hit[size]) / 2) * rect[size] / dimension)
                             for offset, size, dimension in zip(('left', 'top'), ('width', 'height'), image.size))

        def find(label, text):
            return wait_for(lambda: word(label, text), f'{text} in {label}', session)

        def accessible(label, name, optional=False, role=None):
            def children(node):
                node.clear_cache()
                for index in range(node.get_child_count()):
                    if child := node.get_child_at_index(index):
                        yield child

            def walk(node):
                if (node.get_name() == name and (role is None or node.get_role() == role)
                        and node.get_state_set().contains(Atspi.StateType.SHOWING)):
                    return node
                for child in children(node):
                    if found := walk(child):
                        return found
                return None

            def locate():
                while GLib.MainContext.default().iteration(False):
                    pass
                try:
                    for app in children(Atspi.get_desktop(0)):
                        if app.get_process_id() == renderer and (found := walk(app)):
                            return found
                except GLib.Error:
                    pass
                return None

            target = locate() if optional else wait_for(locate, f'accessible {name}', session)
            if label:
                time.sleep(.34)
                frame(label)
            return target

        def click(point, hold=0):
            bounds = state()['outputs'][0]['rect']
            pointer.send(f'move {point[0]} {point[1]} {bounds["width"]} {bounds["height"]}')
            pointer.send('press')
            if hold:
                time.sleep(hold)
            pointer.send('release')

        def press(code, mods=0, group=0):
            for message in (f'm {mods} {group}', f'k {code} 1', f'k {code} 0', 'm 0 0'):
                keyboard.stdin.write(message + '\n')
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == 'ok'

        def rotate(angle):
            run(modes, '--transform', state()['outputs'][0]['name'], angle)
            wait_for(lambda: state()['outputs'][0]['transform'] == ('normal' if angle == '0' else angle),
                     f'transform {angle}', session)

        def resize(width, height):
            run('wlr-randr', '--output', state()['outputs'][0]['name'], '--custom-mode',
                f'{width*2}x{height*2}@60Hz', '--transform', 'normal', '--scale', '2')
            wait_for(lambda: (state()['outputs'][0]['rect']['width'], state()['outputs'][0]['rect']['height']) == (width, height),
                     f'surface {width}×{height}', session)

        def press_control(label, name, hold=0):
            if label:
                accessible(label, name)

            def visible_center():
                control = accessible(None, name, optional=True)
                if control is None:
                    return None
                rect = control.get_extents(Atspi.CoordType.WINDOW)
                bounds = state()['outputs'][0]['rect']
                within_x = 0 <= rect.x < rect.x + rect.width <= bounds['width']
                within_y = 0 <= rect.y < rect.y + rect.height <= bounds['height']
                if within_x and within_y:
                    return rect.x + rect.width//2, rect.y + rect.height//2

            click(wait_for(visible_center, f'{name} in the current output', session), hold)

        resize(*(400, 640) if scale_transition else (390, 630))
        pointer = VirtualPointer(work, env)
        stack.callback(pointer.close)
        if scale_transition:
            assert accessible(None, 'Files').do_action(0)
            assert accessible(None, fixture.name).do_action(0)
            assert accessible(None, 'Edit text').do_action(0)
            press_control(None, 'Keyboard')
            accessible(None, 'Space')
            offset = document_text.index(MATCH) + 2
            doc = accessible(None, 'Text')
            assert Atspi.Text.set_caret_offset(doc, offset)

            def presented_since(start, scale=None):
                log = trace.read_text()
                suffix = log[start:]
                submits = re.findall(r'^shell-profile submit frame=(\d+) ', suffix, re.M)
                if not submits or not re.search(rf'^shell-profile presented frame={submits[-1]} ', suffix, re.M):
                    return None
                if not cpu and not re.search(rf'^shell-profile glass frame={submits[-1]} ', suffix, re.M):
                    return None
                if scale is None:
                    return True
                surface = re.search(r'\.get_layer_surface\(new id zwlr_layer_surface_v1' + ID
                                    + r', (wl_surface' + ID + r'), [^\n]*"mainline-shell"\)', log)
                frames = committed_buffers(log, surface[1]) if surface else []
                expected = {'shm': (round(400 * scale), round(640 * scale)), 'buffer_scale': 1,
                            'preferred_scale': round(120 * scale), 'destination': (400, 640)}
                return expected if frames and frames[-1] == expected else None

            def sample(label, scale):
                doc = accessible(None, 'Text')
                assert Atspi.Text.get_text(doc, 0, -1) == document_text
                assert Atspi.Text.get_caret_offset(doc) == offset
                field = doc.get_extents(Atspi.CoordType.WINDOW)
                region = tuple(round(v * scale) for v in (field.x + 22, field.y + 16,
                                                          field.x + field.width - 22,
                                                          field.y + field.height - 5))
                with Image.open(frame(label)) as image:
                    assert image.size == (round(400 * scale), round(640 * scale))
                    return (field.x, field.y, field.width, field.height), image.crop(region).convert('RGB')

            results = []
            for percentage in (125, 150, 100, 200):
                scale = percentage / 100
                start = trace.stat().st_size
                run('wlr-randr', '--output', state()['outputs'][0]['name'], '--scale', str(scale),
                    '--custom-mode', f'{round(400 * scale)}x{round(640 * scale)}@60Hz')
                protocol = wait_for(lambda: presented_since(start, scale), f'presented {percentage}% editor', session)
                original_rect, original = sample(f'{percentage}-retained', scale)
                # Make a fresh Pango layout at the same scale and restore the
                # exact document and caret before comparing the painted pixels.
                assert Atspi.EditableText.set_text_contents(accessible(None, 'Text'), document_text + 'x')
                wait_for(lambda: Atspi.Text.get_text(accessible(None, 'Text'), 0, -1) == document_text + 'x',
                         'temporary editor layout', session)
                assert Atspi.EditableText.set_text_contents(accessible(None, 'Text'), document_text)
                start = trace.stat().st_size
                assert Atspi.Text.set_caret_offset(accessible(None, 'Text'), offset)
                wait_for(lambda: presented_since(start), 'presented editor with restored caret', session)
                fresh_rect, fresh = sample(f'{percentage}-fresh', scale)
                assert fresh_rect == original_rect
                assert fresh.convert('L').getextrema()[0] < 85
                difference = ImageChops.difference(original, fresh)
                results.append({'percentage': percentage, 'rect': original_rect, 'buffer': protocol,
                                'comparison_pixels': fresh.width * fresh.height,
                                'different_region': difference.getbbox()})
                (result / 'density-receipt.json').write_text(json.dumps(results, indent=2) + '\n')
                assert difference.getbbox() is None, results[-1]
            press_control(None, 'Space')
            expected = document_text[:offset] + ' ' + document_text[offset:]
            wait_for(lambda: Atspi.Text.get_text(accessible(None, 'Text'), 0, -1) == expected
                     and Atspi.Text.get_caret_offset(accessible(None, 'Text')) == offset + 1,
                     'inline keyboard text at the scaled UTF-8 caret', session)
            frame('scaled-keyboard-insert')
            return
        if link_scale:
            assert accessible(None, 'Files').do_action(0)
        else:
            click(find('01-home', 'Files'))
        keyboard = stack.enter_context(subprocess.Popen([build_input(work)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == 'ready'

        def entry_named(label):
            return accessible(None, label, optional=True, role=Atspi.Role.ENTRY)

        def wait_entry(label):
            def mapped_entry():
                entry = entry_named(label)
                if entry and entry.get_state_set().contains(Atspi.StateType.EDITABLE):
                    rect = entry.get_extents(Atspi.CoordType.WINDOW)
                    if rect.width > 0 and rect.height > 0:
                        return entry
                return None

            return wait_for(mapped_entry, f'mapped editable {label}', session)

        def contents(label):
            entry = entry_named(label)
            return Atspi.Text.get_text(entry, 0, -1) if entry else None

        def assert_entry(label, expected):
            entry = wait_entry(label)
            actual = Atspi.Text.get_text(entry, 0, -1)
            assert actual == expected, f'{label} has {actual!r}, expected {expected!r}'
            offset = Atspi.Text.get_caret_offset(entry)
            assert offset == len(expected), f'{label} caret at {offset}, expected {len(expected)}'

        def touch_rect(name, label=None, width=None):
            def ready():
                target = accessible(None, name, optional=True)
                if target:
                    rect = target.get_extents(Atspi.CoordType.WINDOW)
                    if rect.height == 48 and rect.width >= 48 and (width is None or width(rect.width)):
                        return rect
                return None
            rect = wait_for(ready, f'{name} at 48 lp', session)
            if label:
                time.sleep(.34)
                frame(label)
            return rect

        def find_query_word(label, expected):
            def painted_word():
                rect = wait_entry('Find in document').get_extents(Atspi.CoordType.WINDOW)
                path = frame(label)
                bounds = state()['outputs'][0]['rect']
                with Image.open(path) as image:
                    sx, sy = image.width / bounds['width'], image.height / bounds['height']
                    # Crop out the lens, caret and neighboring touch controls.
                    query = image.crop((round((rect.x + 42) * sx), round((rect.y + 10) * sy),
                                        round((rect.x + rect.width - 12) * sx),
                                        round((rect.y + rect.height - 10) * sy))).convert('L')
                    query = ImageOps.autocontrast(query).resize((2 * query.width, 2 * query.height))
                crop = result / (label + '-entry.png')
                query.save(crop)
                text = subprocess.check_output(['tesseract', crop, 'stdout', '--psm', '7'], text=True,
                                               env=dict(env, OMP_THREAD_LIMIT='1'), stderr=subprocess.DEVNULL,
                                               timeout=10)
                return expected.casefold() in text.casefold()
            wait_for(painted_word, f'visible Find query word {expected}', session)

        accessible(None, 'Folder actions')
        if link_properties or link_scale:
            def open_link_properties():
                press_control('link-files', f'Actions for {link.name}')
                press_control('link-menu', 'Properties')
                return accessible(None, 'Properties', role=Atspi.Role.FRAME)

            screen = open_link_properties()
            assert link.name in screen.get_description() and fixture.name in screen.get_description()
            assert accessible(None, 'Apps', optional=True) is None
            assert not accessible(None, 'Open resolved target').get_state_set().contains(Atspi.StateType.ENABLED)
            layouts = {}
            viewports = () if link_scale else (
                ('portrait', 360, 800, '0'), ('compact', 320, 520, '0'),
                ('landscape-90', 360, 800, '90'), ('landscape-270', 540, 1204, '270'),
                ('portrait-return', 360, 800, '0'),
            )
            for name, width, height, angle in viewports:
                resize(width, height)
                if angle != '0':
                    rotate(angle)
                w, h = (width, height) if angle == '0' else (height, width)
                control_width = (min(w, 720) - 44) // 2
                resolve = touch_rect('Resolve link', width=lambda value: value == control_width)
                follow = touch_rect('Open resolved target', width=lambda value: value in (control_width, control_width + 1))
                assert resolve.y == follow.y and 0 <= resolve.x < follow.x < w and resolve.y + 48 <= h - 20
                shot = frame(f'link-{name}')
                with Image.open(shot) as image:
                    assert image.size == (2 * w, 2 * h), image.size
                layouts[name] = {label: [rect.x, rect.y, rect.width, rect.height]
                                 for label, rect in [('resolve', resolve), ('follow', follow)]}
                if angle == '90':
                    press(109)  # Page Down keeps both operations visible while scrolling the facts.
                    touch_rect('Resolve link', 'link-landscape-scrolled', lambda value: value == control_width)
            if link_scale:
                for percentage in (200, 100, 125, 150):
                    scale = percentage / 100
                    pixels = (round(360 * scale), round(800 * scale))
                    run('wlr-randr', '--output', state()['outputs'][0]['name'], '--scale', str(scale),
                        '--custom-mode', f'{pixels[0]}x{pixels[1]}@60Hz')
                    target = state()['outputs'][0]
                    assert target['scale'] == scale and target['rect']['width'] == 360
                    assert target['rect']['height'] == 800 and target['transform'] == 'normal'
                    controls = {}
                    for label in ('Resolve link', 'Open resolved target'):
                        rect = touch_rect(label, width=lambda width: width == 158)
                        controls[label] = [rect.x, rect.y, rect.width, rect.height]

                    def painted():
                        shot = frame(f'link-scale-{percentage}')
                        with Image.open(shot) as image:
                            if image.size != pixels:
                                return None
                            box = tuple(round(v * scale) for v in (64, 130, 328, 191))
                            crop = image.crop(box).convert('L')
                        enlarged = crop.resize((crop.width * 2, crop.height * 2), Image.Resampling.LANCZOS)
                        crop_path = result / f'link-label-{percentage}.png'
                        enlarged.save(crop_path)
                        tsv = subprocess.check_output(
                            ['tesseract', crop_path, 'stdout', '--psm', '11', 'tsv'],
                            text=True, env=dict(env, OMP_THREAD_LIMIT='1'), stderr=subprocess.DEVNULL, timeout=5)
                        for item in csv.DictReader(io.StringIO(tsv), delimiter='\t'):
                            if item['text'].casefold() == 'symbolic':
                                return round(130 + int(item['top']) / (2 * scale))
                        return None

                    layouts[percentage] = {'controls_lp': controls, 'png_size': pixels, 'symbolic_label_top_lp':
                                           wait_for(painted, f'painted Symbolic link label at {percentage}%', session)}
                (result / 'link-scale.json').write_text(json.dumps(layouts, indent=2) + '\n')
                reference = layouts[200]
                assert all(phase['controls_lp'] == reference['controls_lp'] for phase in layouts.values()), layouts
                assert all(abs(phase['symbolic_label_top_lp'] - reference['symbolic_label_top_lp']) <= 2
                           for phase in layouts.values()), layouts

            press_control(None, 'Back')
            accessible(None, link.name)
            open_link_properties()
            press_control(None, 'Resolve link')

            def resolved():
                frame_node = accessible(None, 'Properties', optional=True, role=Atspi.Role.FRAME)
                return frame_node and f'VOLUME: /{fixture.name}' in frame_node.get_description()

            wait_for(resolved, 'real relative symlink resolved in its volume', session)
            target = accessible('link-resolved', 'Open resolved target')
            assert target.get_state_set().contains(Atspi.StateType.ENABLED)
            press_control(None, 'Open resolved target')
            accessible('link-opened-real-target', 'Text file', role=Atspi.Role.FRAME)
            if link_scale:
                # Sample the resolved document's second line without the
                # refracting frame, title, pointer, or neighboring labels.
                def target_ink():
                    shot = frame('link-opened-real-target')
                    with Image.open(shot) as image:
                        if image.size != (540, 1200):
                            return None
                        box = tuple(round(v * 1.5) for v in (30, 141, 96, 165))
                        crop = image.crop(box).convert('L')
                    field = result / 'resolved-line.png'
                    crop.resize((crop.width * 3, crop.height * 3), Image.Resampling.LANCZOS).save(field)
                    return subprocess.check_output(
                        ['tesseract', field, 'stdout', '--psm', '7'], text=True, stderr=subprocess.DEVNULL,
                        env=dict(env, OMP_THREAD_LIMIT='1'), timeout=5).strip() == 'Needle'

                wait_for(target_ink, 'painted text in the resolved file', session)
            else:
                find('link-opened-real-target', 'Needle')
            assert link.is_symlink() and link.readlink() == Path(fixture.name) and fixture.read_text() == BASE
            receipt = {'link': link.name, 'resolved': fixture.name,
                       'output_scale': state()['outputs'][0]['scale'], 'layouts': layouts,
                       'inspected_and_opened_real_target': True, 'back_to_files': True, 'cpu_requested': cpu}
            (result / 'receipt.json').write_text(json.dumps(receipt, ensure_ascii=False, indent=2) + '\n')
            print(json.dumps(receipt, ensure_ascii=False))
            return

        resize(320, 520)
        press(38, 4)  # Ctrl+L enters the independent Files path editor
        entry = wait_entry('Folder path')
        assert Atspi.EditableText.set_text_contents(entry, '/PathChec')
        try:
            assert_entry('Folder path', '/PathChec')
        except (AssertionError, RuntimeError):
            frame('25-edit-path-before-rotation-failure')
            raise
        rotate('90')
        touch_rect('Open folder', '26-edit-path-landscape')
        assert_entry('Folder path', '/PathChec')
        press_control(None, 'k')
        wait_for(lambda: contents('Folder path') == '/PathCheck', 'edited rotated Files path', session)
        resize(820, 650)
        touch_rect('Open folder', '26b-edit-path-tablet')
        assert_entry('Folder path', '/PathCheck')
        press_control(None, 'Enter')
        accessible('27-opened-real-path', marker.name)
        press(38, 4)
        assert Atspi.EditableText.set_text_contents(wait_entry('Folder path'), '/')
        assert_entry('Folder path', '/')
        press_control(None, 'Open folder')
        resize(390, 630)
        press_control('02-files', 'Notebook.txt')
        press_control('03-reader', 'Edit text')
        doc = accessible('04-editor', 'Text')
        assert Atspi.Text.get_text(doc, 0, -1) == BASE
        assert doc.get_state_set().contains(Atspi.StateType.MULTI_LINE)
        # With the normal status row present, its swipe still opens the shade.
        pointer.send('move 195 16 390 630')
        pointer.send('press')
        for y in (70, 165, 250):
            pointer.send(f'move 195 {y} 390 630')
        pointer.send('release')
        press_control('04-editor-status-panel', 'Close')
        assert Atspi.Text.get_text(accessible(None, 'Text'), 0, -1) == BASE
        press(33, 4)  # Ctrl+F
        accessible('05-find', 'Find in document')
        query = 'First Startmark ' + 'Find in a long document with many words ' * 3 + 'Findtail'
        assert Atspi.EditableText.set_text_contents(wait_entry('Find in document'), query)
        wait_for(lambda: contents('Find in document') == query, 'long Find query', session)
        press(107)  # End follows the real caret to the last word.
        resize(360, 320)
        field = touch_rect('Find in document', '05-compact-find-ime')
        actions = [touch_rect(action, width=lambda width: width == 48)
                   for action in ('Find next', 'Keyboard', 'Close search')]
        assert_entry('Find in document', query)
        body = accessible(None, 'Text').get_extents(Atspi.CoordType.WINDOW)
        first_key = accessible(None, '1').get_extents(Atspi.CoordType.WINDOW)
        assert field.y + field.height <= body.y and body.height >= 56, (field, body)
        assert body.y + body.height <= first_key.y, (body, first_key)
        assert all(action.y == field.y for action in actions), (field, actions)
        assert all(left.x + left.width <= right.x for left, right in zip([field] + actions, actions))
        find_query_word('05-compact-find-query-tail', 'Findtail')
        press_control(None, 'Keyboard')
        wait_for(lambda: not accessible(None, 'Space', optional=True), 'hidden Find keyboard', session)
        assert_entry('Find in document', query)
        # Hiding this keyboard replaces the compact search row with the
        # title bar. Wait for the newly positioned Keyboard target.
        def find_keyboard_restored():
            target = accessible(None, 'Keyboard', optional=True)
            if target:
                rect = target.get_extents(Atspi.CoordType.WINDOW)
                if rect.y > actions[1].y:
                    return rect
            return None

        restored_key = wait_for(find_keyboard_restored, 'Keyboard restored to the title bar', session)
        click((restored_key.x + restored_key.width // 2, restored_key.y + restored_key.height // 2))
        accessible(None, 'Space')
        press(102)  # Home reveals the beginning of the long query.
        resize(360, 800)
        rotate('90')
        accessible('05-landscape-find-ime', 'Space')
        landscape_field = touch_rect('Find in document')
        landscape_close = touch_rect('Close search')
        landscape_first_key = accessible(None, '1').get_extents(Atspi.CoordType.WINDOW)
        assert landscape_field.y == landscape_close.y, (landscape_field, landscape_close)
        assert landscape_close.x + landscape_close.width <= landscape_first_key.x, (
            landscape_close, landscape_first_key)
        find_query_word('05-landscape-find-query-start', 'Startmark')
        press(107)
        assert_entry('Find in document', query)
        find_query_word('05-landscape-find-query-tail', 'Findtail')
        resize(390, 630)
        assert Atspi.EditableText.set_text_contents(wait_entry('Find in document'), '')
        wait_for(lambda: contents('Find in document') == '', 'cleared Find query', session)
        for code in (40, 21, 36, 49):  # Єнот using the Ukrainian XKB layout
            press(code, 1 if code == 40 else 0, group=1)
        wait_for(lambda: contents('Find in document') == MATCH, 'typed Cyrillic query', session)
        find_entry=wait_entry('Find in document')
        assert Atspi.Text.set_caret_offset(find_entry,2)
        assert Atspi.Text.get_caret_offset(find_entry)==2
        assert not Atspi.Text.set_caret_offset(find_entry,len(MATCH)+1)
        press(30)
        wait_for(lambda: contents('Find in document') == MATCH[:2]+'a'+MATCH[2:],
                 'typing at the accessible Find caret', session)
        assert Atspi.Text.get_caret_offset(find_entry)==3
        press(14)
        wait_for(lambda: contents('Find in document') == MATCH, 'restored accessible Find query', session)
        press(102)  # Home
        press(106)  # Right across Є
        press(14)  # Backspace removes the whole multi-byte character.
        wait_for(lambda: contents('Find in document') == MATCH[1:], 'UTF-8 Backspace in Find', session)
        press(40, 1, group=1)
        press(107)  # End
        press(105)  # Left
        press(111)  # Delete removes the final multi-byte character.
        wait_for(lambda: contents('Find in document') == MATCH[:-1], 'UTF-8 Delete in Find', session)
        press(49, group=1)
        field_at_pointer = touch_rect('Find in document')
        click((field_at_pointer.x + 42, field_at_pointer.y + field_at_pointer.height // 2))
        press(30)  # Insert a before the first character at the clicked caret.
        wait_for(lambda: contents('Find in document') == 'a' + MATCH, 'insertion at the pointed Find caret', session)
        press(14)
        wait_for(lambda: contents('Find in document') == MATCH, 'restored Cyrillic query', session)
        press(107)
        press(28)
        doc = accessible('06-match', 'Text')
        assert Atspi.Text.get_n_selections(doc) == 1
        selected = Atspi.Text.get_selection(doc, 0)
        assert Atspi.Text.get_text(doc, selected.start_offset, selected.end_offset) == MATCH
        press(46, 4)  # Ctrl+C, the matched range
        press(1)  # close Find
        wait_for(lambda: not accessible(None, 'Find in document', optional=True), 'closed Find bar', session)
        doc = accessible('07-edit', 'Text')
        wait_for(lambda: Atspi.Text.get_text(doc, 0, -1) == BASE, 'unchanged UTF-8 document', session)
        keyboard_control = accessible(None, 'Keyboard').get_extents(Atspi.CoordType.WINDOW)
        assert keyboard_control.width == keyboard_control.height == 48, keyboard_control
        click((keyboard_control.x + 24, keyboard_control.y + 24))
        accessible('08-ime-portrait', 'Space')
        rotate('90')
        accessible('09-ime-landscape', 'Space')
        before = Atspi.Text.get_caret_offset(accessible(None, 'Text'))
        assert 0 < before <= len(BASE), before
        press_control(None, 'Space')
        typed = BASE[:before] + ' ' + BASE[before:]
        def document_equals(content):
            doc = accessible(None, 'Text', optional=True)
            return doc and Atspi.Text.get_text(doc, 0, -1) == content

        wait_for(lambda: document_equals(typed), 'inline keyboard text at the rotated caret', session)
        rect = accessible(None, 'Keyboard').get_extents(Atspi.CoordType.WINDOW)
        assert rect.width == rect.height == 48, rect
        rotate('270')
        accessible('10-ime-landscape-270', 'Space')
        rotate('0')
        accessible('11-ime-portrait-return', 'Space')
        assert document_equals(typed)
        assert Atspi.Text.get_caret_offset(accessible(None, 'Text')) == before + 1
        press(1)
        wait_for(lambda: not accessible(None, 'Space', optional=True), 'closed keyboard', session)
        resize(320, 520)
        rect = accessible('11b-compact', 'Keyboard').get_extents(Atspi.CoordType.WINDOW)
        assert rect.width == rect.height == 48, rect
        click((rect.x + 24, rect.y + 24))
        accessible('11c-compact-ime', 'Space')
        press(1)
        wait_for(lambda: not accessible(None, 'Space', optional=True), 'closed compact keyboard', session)
        resize(390, 630)
        press(30, 4)  # Ctrl+A
        press(47, 4)  # Ctrl+V reads the mobile Wayland selection back into the document
        wait_for(lambda: document_equals(MATCH), 'pasted UTF-8 selection', session)
        press(28)
        wait_for(lambda: document_equals(REPLACEMENT), 'new line after the pasted UTF-8 selection', session)
        frame('12-draft')
        assert fixture.read_text() == BASE, 'edit wrote to disk before review'
        press(31, 4)  # Ctrl+S opens the existing review
        press_control('13-write-review', 'Hold to save', 2.16)
        wait_for(lambda: fixture.read_text() == REPLACEMENT, 'real SHA-checked file write', session)
        frame('14-saved')
        press_control('15-new-draft', 'Edit text')
        wait_for(lambda: document_equals(REPLACEMENT), 'reopened stored document', session)
        press(30)  # a regular edit must require discard confirmation
        wait_for(lambda: document_equals('a' + REPLACEMENT), 'new unsaved edit', session)
        press_control(None, 'Back')
        press_control('16-discard', 'Hold 1 second to discard', .14)
        assert fixture.read_text() == REPLACEMENT
        press_control(None, 'Keep editing')
        wait_for(lambda: document_equals('a' + REPLACEMENT), 'draft after keep editing', session)
        press_control(None, 'Back')
        press_control(None, 'Hold 1 second to discard', 1.18)
        accessible('17-after-discard', 'Folder actions')
        assert fixture.read_text() == REPLACEMENT
        press_control('18-open-original', 'Notebook.txt')
        press_control(None, 'Edit text')
        press(30)  # make a second draft before testing conflict rules
        draft = 'a' + REPLACEMENT
        wait_for(lambda: document_equals(draft), 'draft to save as', session)
        fixture.write_text('Changed by another process')
        press(31, 4)  # Ctrl+S must keep the original version guard
        press_control('19-stale-write-review', 'Hold to save', 2.16)
        error = accessible('20-stale-original', 'Not completed')
        assert 'FILE_CHANGED' in error.get_description()
        assert fixture.read_text() == 'Changed by another process'
        press_control(None, 'Keep editing')
        wait_for(lambda: document_equals(draft), 'draft retained after stale rejection', session)

        resize(320, 520)
        touch_rect('Save as')
        press_control(None, 'Save as')
        entry = wait_entry('NEW PATH')
        assert Atspi.Text.get_text(entry, 0, -1) == '/Notebook.txt'
        long_target = '/' + '/'.join(['long-directory-component'] * 12) + '/review.txt'
        assert Atspi.EditableText.set_text_contents(entry, long_target)
        rotate('90')
        touch_rect('Review')
        press_control(None, 'Review')
        touch_rect('Next', '20b-paginated-target-review')
        hold = accessible(None, 'Hold to save')
        assert not hold.get_state_set().contains(Atspi.StateType.ENABLED), 'review must show every target page'
        press_control(None, 'Next')
        wait_for(lambda: (control := accessible(None, 'Previous', optional=True))
                 and control.get_state_set().contains(Atspi.StateType.ENABLED), 'review advanced to a later page', session)
        press_control(None, 'Cancel')
        wait_for(lambda: contents('NEW PATH') == long_target, 'paginated target retained after cancel', session)
        rotate('0')
        entry = wait_entry('NEW PATH')
        original_path = '/Drafts/Нотатка.tx'
        assert Atspi.EditableText.set_text_contents(entry, original_path)
        touch_rect('Review', '21-save-as-portrait')
        rotate('90')
        touch_rect('Review', '22-save-as-landscape')
        assert contents('NEW PATH') == original_path
        assert Atspi.Text.get_caret_offset(wait_entry('NEW PATH')) == len(original_path)
        press_control(None, 't')
        full = '/Drafts/' + duplicate.name
        wait_for(lambda: contents('NEW PATH') == full, 'inline keyboard completed the rotated path', session)
        rotate('270')
        touch_rect('Review', '23-save-as-rotated')
        assert contents('NEW PATH') == full
        press_control(None, 'Review')
        touch_rect('Hold to save', '24-save-as-review')
        assert not duplicate.exists()
        press_control(None, 'Hold to save', .14)
        assert not duplicate.exists(), 'brief tap must not write the copy'
        press_control(None, 'Cancel')
        wait_for(lambda: contents('NEW PATH') == full, 'exact reviewed path after cancel', session)
        press_control(None, 'Review')
        press_control(None, 'Hold to save', 2.16)
        wait_for(lambda: duplicate.exists() and duplicate.read_text() == draft, 'created independent UTF-8 copy', session)
        assert fixture.read_text() == 'Changed by another process'

        press_control(None, 'Edit text')
        press_control(None, 'Save as')
        entry = wait_entry('NEW PATH')
        assert Atspi.Text.get_text(entry, 0, -1) == full
        press_control(None, 'Review')
        press_control(None, 'Hold to save', 2.16)
        error = accessible('25-copy-collision', 'Not completed')
        assert 'IO_ERROR' in error.get_description() and 'File exists' in error.get_description()
        assert duplicate.read_text() == draft and fixture.read_text() == 'Changed by another process'
        press_control(None, 'Keep editing')
        wait_for(lambda: document_equals(draft), 'editor still open after copy collision', session)
        print(json.dumps({'file': fixture.name, 'original_bytes': len(BASE.encode()), 'saved_bytes': len(REPLACEMENT.encode()),
                          'rotations': ['90', '270', '0'], 'clipboard_match': MATCH, 'discard_checked': True, 'create_only': True, 'stale_write_rejected': True,
                          'rotated_path_edit': True, 'paginated_review': True, 'cpu_requested': cpu,
                          'compact_find': {'viewport_lp': [360, 320], 'field_lp': [field.x, field.y, field.width, field.height],
                                           'document_lp': [body.x, body.y, body.width, body.height],
                                           'landscape_field_lp': [landscape_field.x, landscape_field.y,
                                                                  landscape_field.width, landscape_field.height],
                                           'visible_query_tail_after_rotation': True,
                                           'utf8_keyboard_and_pointer_edits': True}}, indent=2))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stage', type=Path, required=True)
    parser.add_argument('--artifacts', type=Path, required=True)
    parser.add_argument('--cpu', action='store_true')
    scenario = parser.add_mutually_exclusive_group()
    scenario.add_argument('--link-properties', action='store_true', help='exercise a real symbolic link in Files')
    scenario.add_argument('--link-scale', action='store_true', help='keep symbolic link properties through live DPI changes')
    scenario.add_argument('--scale-transition', action='store_true', help='compare editor ink after live DPI changes')
    options = parser.parse_args()
    options.artifacts.mkdir(parents=True, exist_ok=True)
    run_editor(options.stage.resolve(), options.artifacts.resolve(), options.cpu, options.link_properties,
               options.scale_transition, options.link_scale)


if __name__ == '__main__':
    main()
