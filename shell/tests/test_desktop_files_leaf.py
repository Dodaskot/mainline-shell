#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the PC child pages of Files, including the text editor and native media views.

Every check uses the real file helper and the private desktop: fixed 40 lp controls, a text
area across the window, AT-SPI text and caret, Save with its review hold, Save as through the
existing dialog, Discard edits, Permissions and a fitted photo, with no phone keyboard or arrows.
"""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import select
import subprocess
import time

from PIL import Image, ImageChops
from private_bus import start_private_test
from test_desktop_fractional_scale import committed_buffers, foreground_samples
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for

OUTPUT = 'HEADLESS-1'
FILES = 'org.dodaskot.MainlineShell.Files'
PHONE = ('Backspace', 'Space', 'Enter', '↑', '↓', 'Volume', 'Keyboard')


def exercise(stage, out, gpu, density=False, reference=None, photo_density=False, gesture_dock=False,
             player_fullscreen=False):
    import gi
    gi.require_version('Atspi', '2.0')
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ['XDG_RUNTIME_DIR'])
    home = runtime/'home'
    config = Path(os.environ['XDG_CONFIG_HOME'])
    (config/'mainline-shell').mkdir(mode=0o700, parents=True)
    settings = {'language': 0, 'theme': 'daylight', 'animation': 5, 'effects': 2 if gpu else 1}
    if density:
        settings.update(glass_motion=False, glass_gpu=gpu)
    (config/'mainline-shell/settings.json').write_text(json.dumps(settings))
    dock_mode = 'gesture' if gesture_dock else 'always'
    (config/'mainline-shell/desktop.json').write_text(json.dumps({'panel_defaults': {'height': 38, 'dock_mode': dock_mode}}))
    (config/'user-dirs.dirs').write_text('XDG_DOCUMENTS_DIR="$HOME/Documents"\nXDG_PICTURES_DIR="$HOME/Pictures"\n')
    documents, pictures = home/'Documents', home/'Pictures'
    documents.mkdir(parents=True)
    pictures.mkdir(parents=True)
    notes = documents/'Notes.txt'
    notes.write_text('Mainline Shell\nDaylight design notes' + (' — Київ café' if density else '') + '\n')
    copy = documents/'Copy.txt'
    Image.new('RGB', (640, 360), (60, 140, 220)).save(pictures/'Wide.png')
    if player_fullscreen:
        subprocess.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'color=red:s=320x180:r=8:d=32',
                        '-f', 'lavfi', '-i', 'color=blue:s=320x180:r=8:d=48', '-filter_complex',
                        '[0:v][1:v]concat=n=2:v=1:a=0[v]', '-map', '[v]', '-c:v', 'mpeg4', '-threads', '1',
                        '-g', '8', str(pictures/'Clip.mp4')], check=True, timeout=20)
    lib = stage/'lib/mainline-shell'
    control = lib/'mainline-desktop-control'
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT='1',
               MAINLINE_SHELL_DESKTOP='1', MAINLINE_SHELL_GPU=str(lib/'glass_gpu') if gpu else '0',
               WLR_HEADLESS_OUTPUTS='2' if density else '1', GDK_BACKEND='wayland', GTK_USE_PORTAL='0',
               DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={runtime}/absent-system', XKB_DEFAULT_LAYOUT='us')
    env.pop('MAINLINE_SHELL_SESSION_PROFILE', None)
    if player_fullscreen:
        null_audio = runtime/'alsa.conf'
        null_audio.write_text('pcm.!default { type null }\n')
        env.update(ALSA_CONFIG_PATH=str(null_audio), PULSE_SERVER=f'unix:{runtime}/absent-pulse')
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
        if density:
            run('wlr-randr', '--output', OUTPUT, '--custom-mode', '1920x2560@60Hz', '--scale', '2', '--pos', '0,0',
                '--output', 'HEADLESS-2', '--custom-mode', '2560x1440@60Hz', '--scale', '2' if reference else '1',
                '--pos', '960,0')
        else:
            run('wlr-randr', '--output', OUTPUT, '--custom-mode', '2560x1440@60Hz', '--scale', '1.5')
        shell = stack.enter_context(process([lib/'native-session-start'], env, out/'chrome.log'))

        def chrome_painted():
            path = out/'desktop-ready.png'
            run('grim', '-o', OUTPUT, path)
            with Image.open(path) as frame:
                return max(frame.getpixel((frame.width//2, frame.height//2))[:3]) > 10
        wait_for(chrome_painted, 'native wallpaper', shell)
        run(control, 'focus-output', OUTPUT)
        files_env = dict(env, MAINLINE_SHELL_SIZE='880x700' if density else '1040x712')
        if density:
            files_env.update(WAYLAND_DEBUG='client', MAINLINE_SHELL_PROFILE='1',
                             MAINLINE_MATERIAL_TRACE=str(out/'material.log'))
        files = stack.enter_context(process([stage/'bin/mainline-shell', '--desktop-page', 'files'],
                                            files_env, out/'files.log'))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == 'ready'
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def find(name, role=None, *, app_name=None):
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
                    if app and (app.get_name() == app_name if app_name else app.get_process_id() == files.pid):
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
            rects = [o['rect'] for o in state()['outputs'] if o['active']]
            width = max(r['x'] + r['width'] for r in rects)
            height = max(r['y'] + r['height'] for r in rects)
            pointer.send(f'move {x} {y} {width} {height}')

        def node(name, role=None):
            return wait_for(lambda: find(name, role), name, files)

        def centre(name, role=None):
            target = box(name, role)
            rect = window()['rect']
            return rect['x']+target['x']+target['width']//2, rect['y']+target['y']+target['height']//2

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
            def laid_out():
                target = find(name, role)
                if target:
                    area = target.get_extents(Atspi.CoordType.WINDOW)
                    if area.width > 0 and area.height > 0:
                        return area
            area = wait_for(laid_out, f'{name} has visible bounds', files)
            return dict(x=area.x, y=area.y, width=area.width, height=area.height)

        def no_phone_controls(where):
            found = [label for label in PHONE if find(label)]
            assert not found, (where, found)

        def capture(tag, output_name=OUTPUT):
            run('grim', '-o', output_name, out/f'{tag}.png')

        def shown_fullscreen_dock(output_name, full):
            if gesture_dock:
                move(full['x'] + full['width']//2, full['y'] + full['height']-6)
                pointer.send('press')
                pointer.send('release')

            def expanded_dock():
                search = find('Search apps (Super+Space)', Atspi.Role.PUSH_BUTTON,
                              app_name=f'Mainline Shell panel — {output_name}')
                if search:
                    panel = search.get_parent()
                    while panel and panel.get_role() not in (Atspi.Role.FRAME, Atspi.Role.WINDOW):
                        panel = panel.get_parent()
                    if panel:
                        bounds = panel.get_extents(Atspi.CoordType.WINDOW)
                        if bounds.width > 0 and bounds.height == 84:
                            return bounds

            return wait_for(expanded_dock, 'visible dock over fullscreen media', shell)

        def save():
            (out/'receipt.json').write_text(json.dumps(receipt, indent=2)+'\n')

        def leaf_buffer(percentage):
            def rendered():
                trace = (out/'files.log').read_text()
                if gpu:
                    glass = set(re.findall(r'^shell-profile glass frame=(\d+) ', trace, re.M))
                    if not glass.intersection(re.findall(r'^shell-profile presented frame=(\d+) ', trace, re.M)):
                        return None
                frames = committed_buffers(trace)
                expected = (880 * percentage // 100, 700 * percentage // 100)
                if frames and frames[-1]['preferred_scale'] == 120 * percentage // 100 and frames[-1]['shm'] == expected:
                    return frames[-1]
            return wait_for(rendered, f'Files window 880×700 lp at {percentage}%', files)

        def editor_density():
            output = next(o['rect'] for o in state()['outputs'] if o['name'] == OUTPUT)
            move(output['x'] + 10, output['y'] + 10)
            frame = leaf_buffer(200)
            window_box = window()['rect']
            assert window()['output'] == OUTPUT
            regions = {'Caption': [2 * v for v in (57, 14, 185, 38)]}
            expected_labels = {(112, 0, 96): 'Caption'}
            for name in ('Save', 'Save as'):
                b = box(name)
                assert b['height'] == 40
                regions[name] = [2 * v for v in (b['x'] + 35, b['y'] + 9, b['x'] + b['width'] - 9, b['y'] + 30)]
                expected_labels[2*(b['x']+42), 2*b['y'], 2*b['height']] = name
            label = 'editor-density'
            capture(label)
            result = {'buffer': frame, 'window': window_box, 'output': output, 'regions': regions}
            receipt['density'] = result
            if reference:
                baseline = json.loads(reference.read_text())['density']
                assert regions == baseline['regions']
                assert all(window_box[axis] - output[axis] == baseline['window'][axis] - baseline['output'][axis]
                           for axis in ('x', 'y'))
                a = foreground_samples(out/f'{label}.png', window_box, output, regions, coverage=.70,
                                       local_background=gpu)
                b = foreground_samples(reference.with_name(f'{label}.png'), baseline['window'], baseline['output'],
                                       regions, coverage=.70, local_background=gpu)
                result['painted_overlap'] = {name: sum(x & y for x, y in zip(a[name], b[name])) /
                                             sum(x | y for x, y in zip(a[name], b[name])) for name in regions}
                assert min(result['painted_overlap'].values()) >= .94, result['painted_overlap']
            ink = {}
            for line in (out/'material.log').read_text().splitlines():
                fields = line.split()
                if len(fields) == 8 and fields[0] == 'files-foreground' and fields[5] == '2.0000':
                    name = expected_labels.get(tuple(int(fields[n]) for n in (1, 2, 4)))
                    if name:
                        ink[name] = fields[6:]
            result['ink'] = ink
            assert set(ink) == set(regions), ink
            if reference:
                assert ink == baseline['ink'], (ink, baseline['ink'])

        def editor_document_density():
            document = box('Text', Atspi.Role.ENTRY)
            content_x, content_y = document['x'] + 18, document['y'] + 14
            sample_width = 330
            regions = {f'Document line {i+1}': [2*v for v in
                       (content_x, content_y+28*i, content_x+sample_width, content_y+28*(i+1))]
                       for i in range(2)}

            key(33, mods=4)  # Ctrl+F
            field = node('Find in document', Atspi.Role.ENTRY)
            for code in (32, 18, 31, 23, 34, 49):  # design
                key(code)
            wait_for(lambda: Atspi.Text.get_text(field, 0, -1) == 'design', 'typed Find query', files)
            search = box('Find in document', Atspi.Role.ENTRY)
            current = window()['rect']
            move(current['x'] + search['x'] + 42, current['y'] + search['y'] + search['height']//2)
            pointer.send('press')
            pointer.send('release')
            key(45)  # Insert x at the pointed caret, before the existing word.
            wait_for(lambda: Atspi.Text.get_text(field, 0, -1) == 'xdesign', 'pointed Find caret', files)
            key(14)
            wait_for(lambda: Atspi.Text.get_text(field, 0, -1) == 'design', 'restored Find query', files)
            key(28)
            doc = node('Text', Atspi.Role.ENTRY)

            def found_match():
                if Atspi.Text.get_n_selections(doc) != 1:
                    return False
                selection = Atspi.Text.get_selection(doc, 0)
                return Atspi.Text.get_text(doc, selection.start_offset, selection.end_offset) == 'design'

            wait_for(found_match, 'matching document selection', files)
            assert search['height'] == 40
            regions['Find query'] = [2*v for v in (search['x']+42, search['y']+7, search['x']+154, search['y']+34)]
            capture('editor-find')
            result = receipt['density']
            result['document_regions'] = regions
            if reference:
                baseline = json.loads(reference.read_text())['density']
                assert regions == baseline['document_regions']
                mask_pairs = {}
                for name, region in regions.items():
                    image = 'editor-find.png' if name == 'Find query' else 'editor-density.png'
                    mask_pairs[name] = [foreground_samples(path, s['window'], s['output'], {name: region},
                                                           coverage=.70, local_background=gpu)[name]
                                        for path,s in ((out/image, result), (reference.with_name(image), baseline))]
                overlap = {name: sum(x & y for x,y in zip(a,b))/sum(x | y for x,y in zip(a,b))
                           for name,(a,b) in mask_pairs.items()}
                result['document_overlap'] = overlap
                assert min(overlap.values()) >= .96, overlap
            else:
                unchanged = Atspi.Text.get_text(doc, 0, -1)
                result['document_scale_replay'] = {}
                for percentage in (125, 150, 200):
                    run('wlr-randr', '--output', OUTPUT, '--scale', str(percentage/100))
                    result['document_scale_replay'][percentage] = leaf_buffer(percentage)
                    field = node('Find in document', Atspi.Role.ENTRY)
                    doc = node('Text', Atspi.Role.ENTRY)
                    assert Atspi.Text.get_text(field, 0, -1) == 'design'
                    assert Atspi.Text.get_text(doc, 0, -1) == unchanged and found_match()
                    capture(f'editor-find-{percentage}')

        def open_photo():
            click('Photos')
            node('Actions for Wide.png')
            click('Wide.png', double=True)
            node('Set as background')
            for label in ('Zoom in', 'Zoom out', 'Next', 'Back'):
                assert box(label)['height'] == 40, label

        def photo_output_density():
            output = next(o['rect'] for o in state()['outputs'] if o['name'] == OUTPUT)
            move(output['x'] + 10, output['y'] + 10)
            frame = leaf_buffer(200)
            window_box = window()['rect']
            assert window()['output'] == OUTPUT
            def picture(name, aspect, expanded=False):
                capture(name)
                bounds = window()['rect'] if expanded else window_box
                x, y = (2*(bounds[axis]-output[axis]) for axis in ('x', 'y'))
                area = (x, y, x+2*bounds['width'], y+2*bounds['height']) if expanded else (x, y+96, x+1350, y+1280)
                with Image.open(out/f'{name}.png') as screenshot:
                    crop = screenshot.crop(area).convert('RGB')
                fixture = Image.new('RGB', crop.size, (60, 140, 220))
                mask = ImageChops.difference(crop, fixture).convert('L').point(lambda n: 255 if n < 3 else 0)
                if bounds := mask.getbbox():
                    left, top, right, bottom = bounds
                    w, h = right-left, bottom-top
                    if min(w, h) > 160 and (expanded or 0 < left < right < crop.width) and abs(w/h - aspect) < .02:
                        return bounds

            photo = wait_for(lambda: picture('photo-density', 16/9), 'fitted 16:9 photo', files)
            backdrop = box('Set as background')
            assert backdrop['height'] == 40
            regions = {'Caption': [2*v for v in (55, 11, 209, 39)],
                       'Background button': [2*v for v in (backdrop['x']+40, backdrop['y']+7,
                                                           backdrop['x']+backdrop['width']-8, backdrop['y']+34)]}
            for name in ('Zoom in', 'Zoom out', 'Rotate', 'Full screen'):
                button = box(name)
                regions[name] = [2*v for v in (button['x']+8, button['y']+8, button['x']+32, button['y']+32)]
            result = {'buffer': frame, 'window': window_box, 'output': output, 'regions': regions, 'photo': photo}
            receipt['photo_density'] = result
            if reference:
                previous = json.loads(reference.read_text())['photo_density']
                assert regions == previous['regions'] and list(photo) == previous['photo']
                assert all(window_box[axis] - output[axis] == previous['window'][axis] - previous['output'][axis]
                           for axis in ('x', 'y'))
                a = foreground_samples(out/'photo-density.png', window_box, output, regions, coverage=.70)
                b = foreground_samples(reference.with_name('photo-density.png'), previous['window'], previous['output'],
                                       regions, coverage=.70)
                result['painted_overlap'] = {name: sum(x & y for x, y in zip(a[name], b[name])) /
                                             sum(x | y for x, y in zip(a[name], b[name])) for name in regions}
                assert min(result['painted_overlap'].values()) >= .94, result['painted_overlap']
            click('Rotate')
            result['rotated'] = wait_for(lambda: picture('photo-rotated', 9/16), 'fitted 9:16 rotated photo', files)
            click('Rotate')
            click('Rotate')
            click('Rotate')
            assert wait_for(lambda: picture('photo-restored', 16/9), 'restored photo aspect', files) == photo
            click('Full screen')
            wait_for(lambda: window()['fullscreen'] and window()['rect'] == output, 'photo fullscreen output size', files)
            result['fullscreen_window'] = window()['rect']
            result['fullscreen_exit'] = box('Exit full screen')
            assert result['fullscreen_exit']['height'] == 40
            result['fullscreen'] = wait_for(lambda: picture('photo-fullscreen', 16/9, True), 'fullscreen photo', files)
            key(87)  # F11, even if a separate desktop layer covers the in-window button.
            wait_for(lambda: not window()['fullscreen'] and window()['rect'] == window_box, 'restored photo window', files)
            assert wait_for(lambda: picture('photo-window-restored', 16/9), 'windowed photo after fullscreen', files) == photo

            def exit_with_dock(output_name, before_fullscreen, receipt_key):
                full = next(o['rect'] for o in state()['outputs'] if o['name'] == output_name)
                click('Full screen')
                wait_for(lambda: window()['fullscreen'] and window()['rect'] == full,
                         'fullscreen before pointer exit', files)
                dock = shown_fullscreen_dock(output_name, full)
                exit_control = box('Exit full screen')
                dock_top = full['height']-10-dock.height
                result[receipt_key] = {'mode': dock_mode, 'output': output_name, 'fullscreen': full,
                                       'dock_height': dock.height, 'dock_top': dock_top,
                                       'exit_control': exit_control, 'restored': False}
                capture(f'photo-fullscreen-dock-{output_name}', output_name)
                # The negative baseline must fail on real pointer delivery.
                click('Exit full screen')
                wait_for(lambda: not window()['fullscreen'] and window()['rect'] == before_fullscreen,
                         'click exits fullscreen', files)
                assert exit_control['y'] + exit_control['height'] <= dock_top
                result[receipt_key]['restored'] = True

            exit_with_dock(OUTPUT, window_box, 'dock_pointer_exit')
            assert wait_for(lambda: picture('photo-pointer-restored', 16/9), 'photo after pointer exit', files) == photo
            if not reference and not gesture_dock:
                landscape = 'HEADLESS-2'
                run(control, 'window', str(window()['id']), 'move', landscape)
                wait_for(lambda: window()['output'] == landscape, 'move photo to landscape output', files)
                leaf_buffer(100)
                exit_with_dock(landscape, window()['rect'], 'dock_pointer_exit_landscape')

        def player_fullscreen_dock():
            click('Photos')
            node('Actions for Clip.mp4')
            click('Clip.mp4', double=True)
            wait_for(lambda: (button := find('Full screen')) and
                     button.get_state_set().contains(Atspi.StateType.SENSITIVE), 'decoded video in Player', files)

            def sample_ink(name, output, regions):
                capture(name)
                result = {'window': window()['rect'], 'output': output, 'regions': regions}
                receipt[name] = result
                if reference:
                    earlier = json.loads(reference.read_text())[name]
                    assert regions == earlier['regions']
                    for axis in ('x', 'y'):
                        assert result['window'][axis] - output[axis] == earlier['window'][axis] - earlier['output'][axis]
                    masks = [foreground_samples(path, s['window'], s['output'], regions, coverage=.70)
                             for path, s in ((out/f'{name}.png', result), (reference.with_name(f'{name}.png'), earlier))]
                    a, b = masks
                    overlap = {label: sum(x & y for x, y in zip(a[label], b[label])) /
                               sum(x | y for x, y in zip(a[label], b[label])) for label in regions}
                    result['painted_overlap'] = overlap
                    assert min(overlap.values()) >= .94, overlap

            def control_ink(name, offset, width):
                area = box(name)
                assert area['height'] == 40 or (name == 'Pause' and area['height'] == 48), area
                left = area['x'] + (offset if offset is not None else (area['width']-width)//2)
                return [2*v for v in (left, area['y']+7, left+width, area['y']+area['height']-7)]

            output = next(o['rect'] for o in state()['outputs'] if o['name'] == OUTPUT)
            move(output['x']+8, output['y']+8)
            leaf_buffer(200)
            regions = {'Caption': [2*v for v in (55, 12, 208, 38)]}
            for label in ('Music', 'Video', 'Photos', 'Add files'):
                regions[label] = control_ink(label, 41, box(label)['width']-46)
            regions['Pause icon'] = control_ink('Pause', None, 24)
            sample_ink('player-window-ink', output, regions)
            if not reference and not gesture_dock:
                sizes = {name: (box(name)['width'], box(name)['height']) for name in ('Music', 'Video', 'Photos', 'Add files')}
                fractions = receipt['player-window-ink']['scale_replay'] = {}
                for percentage in (125, 150, 200):
                    run('wlr-randr', '--output', OUTPUT, '--scale', str(percentage/100),
                        '--output', 'HEADLESS-2', '--pos', f'{192000//percentage},0')
                    fractions[percentage] = leaf_buffer(percentage)
                    assert all((box(name)['width'], box(name)['height']) == size for name, size in sizes.items())
                    capture(f'player-window-{percentage}')

            def exercise_controls(output_name, name, starting_channel, seek_quarter):
                output = next(o['rect'] for o in state()['outputs'] if o['name'] == output_name)
                window_box = window()['rect']
                click('Full screen')
                wait_for(lambda: window()['fullscreen'] and window()['rect'] == output, 'fullscreen Player output', files)
                dock = shown_fullscreen_dock(output_name, output)
                result = {'mode': dock_mode, 'fullscreen': output, 'dock_top': output['height']-10-dock.height}
                receipt[name] = result

                def visible_colour(label, channel):
                    tag = f'{name}-{label}'
                    capture(tag, output_name)
                    with Image.open(out/f'{tag}.png') as frame:
                        pixel = frame.convert('RGB').getpixel((frame.width//2, frame.height//2))
                        return pixel if pixel[channel] >= 180 and sum(pixel)-pixel[channel] < 48 else None

                result['playing_pixel'] = wait_for(lambda: visible_colour('before-click', starting_channel),
                                                   'video before clicking playback controls', files)
                result['controls'] = {label: box(label) for label in ('Pause', 'Playback position', 'Exit full screen')}
                if output_name == OUTPUT:
                    sample_ink('player-fullscreen-ink', output,
                               {label: control_ink(label, None, 24) for label in ('Pause', 'Exit full screen')})
                click('Pause')
                wait_for(lambda: find('Play') and not find('Pause'), 'fullscreen Pause receives pointer', files, timeout=3)
                result['paused'] = True
                seek = box('Playback position')
                move(output['x']+seek['x']+seek_quarter*seek['width']//4, output['y']+seek['y']+seek['height']//2)
                pointer.send('press')
                pointer.send('release')
                result['seek_pixel'] = wait_for(lambda: visible_colour('after-seek', 2-starting_channel),
                                                'seek presents a frame from the other segment', files)
                click('Play')
                node('Pause')
                click('Exit full screen')
                wait_for(lambda: not window()['fullscreen'] and window()['rect'] == window_box,
                         'pointer restores Player', files)
                result['restored'] = True
                assert all(b['height'] == 40 and b['y']+b['height'] <= result['dock_top'] for b in result['controls'].values())

            exercise_controls(OUTPUT, 'player_fullscreen', 0, 3)
            if not reference and not gesture_dock:
                landscape = 'HEADLESS-2'
                run(control, 'window', str(window()['id']), 'move', landscape)
                wait_for(lambda: window()['output'] == landscape, 'move Player to landscape output', files)
                leaf_buffer(100)
                exercise_controls(landscape, 'player_fullscreen_landscape', 2, 1)

        try:
            wait_for(lambda: window() and window()['focused'], 'Files focused', files)
            if player_fullscreen:
                player_fullscreen_dock()
                return
            if photo_density:
                open_photo()
                photo_output_density()
                return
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
            if density:
                editor_density()
                editor_document_density()
                return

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
            open_photo()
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
    parser.add_argument('--density', action='store_true', help='Capture the editor at 2× in a mixed-scale session')
    parser.add_argument('--photo-density', action='store_true', help='Capture the photo viewer at 2× in a mixed-scale session')
    parser.add_argument('--gesture-dock', action='store_true', help='Raise the gesture dock before the fullscreen photo click')
    parser.add_argument('--player-fullscreen', action='store_true', help='Check Player controls against the desktop dock')
    parser.add_argument('--density-reference', type=Path, help='Compare a uniform 2× session to a mixed-scale receipt')
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.gpu,
             args.density or args.photo_density or args.player_fullscreen or bool(args.density_reference),
             args.density_reference, args.photo_density, args.gesture_dock, args.player_fullscreen)
    print('PASS desktop Player fullscreen controls' if args.player_fullscreen else
          'PASS desktop photo viewer output density' if args.photo_density else
          'PASS desktop Files editor output density' if args.density or args.density_reference else
          'PASS desktop Files editor, dialogs, properties and photo on fixed logical units')
