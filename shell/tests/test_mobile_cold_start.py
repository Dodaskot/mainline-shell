#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Require a visible cold German Daylight Home, Apps and Files on a private native seat."""
import argparse
from contextlib import contextmanager, ExitStack
import csv
import json
import os
from pathlib import Path
import re
import shlex
import signal
import subprocess
import tempfile
import time
import unicodedata
from xml.etree import ElementTree

from PIL import Image, ImageStat

from test_sway_session import VirtualPointer


STARTUP_LIMIT = 8
FRAME_LIMIT = 8
ROTATION_SAMPLE_INTERVAL = .15
ROTATION_DARK_LIMIT_PCT = 15
ROTATION_TRANSFORM = {'normal': 0, '90': 1, '270': 3}
COPY_READY = re.compile(r'zwlr_screencopy_frame_v1#\d+\.ready\((\d+), (\d+), (\d+)\)')
OUTPUT_COMMIT = re.compile(
    r'rotation output output=HEADLESS-1 commit=(\d+) at=(\d+)\.(\d+) transform=(\d+) cover=(\w+)')


def screencopy_ready_ns(trace):
    ready = COPY_READY.search(trace)
    assert ready, ('missing screencopy timestamp', trace)
    hi, lo, ns = map(int, ready.groups())
    return ((hi << 32) | lo) * 10**9 + ns


def rotation_capture_commit(output_trace, copied_ns):
    for seq, sec, ns, transform, cover in OUTPUT_COMMIT.findall(output_trace):
        if int(sec) * 10**9 + int(ns) == copied_ns:
            return {'commit': int(seq), 'transform': int(transform), 'cover': cover}
    raise AssertionError(f'No HEADLESS-1 output commit matched screencopy timestamp {copied_ns}')


def font_paths(paths):
    observed = []
    for path in paths:
        entry = {'path': str(path)}
        try:
            target = path.resolve(strict=True)
            stat = target.stat()
            entry.update(resolved=str(target), inode=stat.st_ino, size=stat.st_size,
                         modified_ns=stat.st_mtime_ns, readable=os.access(target, os.R_OK))
        except OSError as error:
            entry['error'] = error.strerror
        observed.append(entry)
    return observed


def first_frame_trace(text):
    result = {}
    submit = re.search(r'^shell-profile submit frame=1 [^\n]*', text, re.M)
    if submit:
        result['submit'] = submit[0]
        commit = re.search(r'\[\s*([\d.]+)\][^\n]* -> wl_surface#\d+\.commit\(\)', text[submit.end():])
        if commit:
            result['wayland_commit_log_ms'] = float(commit[1])
    presented = re.search(r'shell-profile presented frame=1 .*commit_us=(\d+).*present_ns=(\d+)', text)
    if presented:
        commit_us, present_ns = map(int, presented.groups())
        result.update(present_ns=present_ns, commit_to_present_us=commit_us,
                      profiled_commit_ns=present_ns-commit_us*1000)
    result['font_warnings'] = [line for line in text.splitlines()
                               if 'Pango-WARNING' in line and ('font' in line or 'file not found' in line)]
    return result


@contextmanager
def private_session(command, env, log):
    with log.open('wb') as output:
        child = subprocess.Popen(command, env=env, stdout=output, stderr=subprocess.STDOUT,
                                 start_new_session=True)
        try:
            yield child
        finally:
            # The compositor supervises a private GTK/notification crew. Stop
            # the entire private process group even if its parent exits first.
            for sig, timeout in ((signal.SIGTERM, 3), (signal.SIGKILL, 3)):
                try:
                    os.killpg(child.pid, sig)
                except ProcessLookupError:
                    break
                try:
                    child.wait(timeout=timeout)
                except subprocess.TimeoutExpired:
                    continue
            child.wait(timeout=3)


def normalized(text):
    return ''.join(char for char in unicodedata.normalize('NFKD', text.casefold())
                   if not unicodedata.combining(char))


def rotation_dark_tiles(frame):
    # Check every part of the Daylight output, including its navigation area.
    # Icons and text cover only a small fraction of a tile.
    tiles = []
    for row in range(3):
        bands = []
        for column in range(8):
            tile = frame.crop((frame.width * column // 8, frame.height * row // 3,
                               frame.width * (column + 1) // 8, frame.height * (row + 1) // 3))
            bands.append(round(100 * sum(tile.histogram()[:32]) / (tile.width * tile.height), 2))
        tiles.append(bands)
    return tiles


def traced_renderer_libdir(libdir, work, trace):
    # Keep the package untouched. Only the mobile shell UI emits the client
    # protocol so object IDs from the compositor and navigation cannot collide.
    view = work / 'renderer-trace-lib'
    view.mkdir()
    for entry in libdir.iterdir():
        if entry.name != 'mainline-shell':
            (view / entry.name).symlink_to(entry)
    trace.write_bytes(b'')
    # Helpers forked by the UI may open their own Wayland connections.
    python = work / 'untraced-python'
    python.write_text('#!/bin/sh\nunset WAYLAND_DEBUG\nexec /usr/bin/python3 "$@"\n')
    python.chmod(0o700)
    wrapper = view / 'mainline-shell'
    binary = shlex.quote(str(libdir / 'mainline-shell'))
    dest = shlex.quote(str(trace))
    wrapper.write_text(f'#!/bin/sh\nexec env WAYLAND_DEBUG=client {binary} "$@" '
                       f'--python {shlex.quote(str(python))} 2>>{dest}\n')
    wrapper.chmod(0o700)
    return view


def run(stage, result, arm_replay, fontconfig, trace_renderer=False):
    result.mkdir(parents=True, exist_ok=True)
    libdir = 'lib/mainline-shell-mobile-native' if arm_replay else 'lib/mainline-shell'
    binary = 'mainline-shell-mobile-native' if arm_replay else 'mainline-shell-mobile'
    log = result / 'session.log'
    renderer_log = result / 'renderer-wayland.log' if trace_renderer else log
    receipt = {'arm_replay': arm_replay, 'fontconfig': str(fontconfig) if fontconfig else 'native default',
               'startup_limit_ms': STARTUP_LIMIT * 1000, 'pass': False, 'frames': {}}
    ocr_langs = subprocess.check_output(['tesseract', '--list-langs'], text=True).splitlines()
    ocr_language = 'deu' if 'deu' in ocr_langs else 'eng'
    receipt['ocr_language'] = ocr_language

    def capture_boundary():
        boundary = {'monotonic_ns': time.monotonic_ns()}
        if trace_renderer:
            boundary['trace_bytes'] = renderer_log.stat().st_size
        return boundary

    def screencopy(path, env, timeout, observation, *, rotation=False):
        trace = trace_renderer or rotation
        run = subprocess.run(['grim', path], env=dict(env, WAYLAND_DEBUG='client') if trace else env,
                             stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, timeout=timeout, check=True)
        if trace:
            observation['screencopy_ready_ns'] = screencopy_ready_ns(run.stderr)

    def body_crop(source):
        with Image.open(source) as image:
            return image.crop((0, 0, image.width, image.height * 3 // 4)).convert('L')

    def recognize(path):
        return subprocess.check_output(['tesseract', path, 'stdout', '-l', ocr_language,
                                        '--psm', '11'], stderr=subprocess.DEVNULL, text=True, timeout=8)

    def check_frame(source, name, phrases, *, header=None, forbidden=()):
        path = result / f'{name}.png'
        if source != path:
            source.replace(path)
        # Exclude the independent navigation strip, whose text can be visible
        # while the full-screen C renderer is still computing its first frame.
        body = body_crop(path)
        ocr_input = result / f'{name}-body.png'
        body.save(ocr_input)
        words = recognize(ocr_input)
        (result / f'{name}.txt').write_text(words)
        found = normalized(' '.join(words.split()))
        missing = [phrase for phrase in phrases if normalized(phrase) not in found]
        unexpected = [phrase for phrase in forbidden if normalized(phrase) in found]
        state = receipt['frames'].setdefault(name, {})
        state.update(body_luma=round(ImageStat.Stat(body).mean[0], 2), ocr=words,
                     missing=missing, unexpected=unexpected)
        if header and not (missing or unexpected):
            header_image = result / f'{name}-header.png'
            body.crop((0, 0, body.width, body.height // 5)).save(header_image)
            state['header_ocr'] = recognize(header_image)
            lines = {normalized(line.strip()) for line in state['header_ocr'].splitlines()}
            if normalized(header) not in lines:
                missing.append(f'{header} (header)')
        return not (missing or unexpected)

    try:
        with tempfile.TemporaryDirectory(prefix='ml-cold.') as tmp, ExitStack() as stack:
            work = Path(tmp)
            env = dict(os.environ)
            for key in ('WAYLAND_DISPLAY', 'WAYLAND_SOCKET', 'DISPLAY', 'SWAYSOCK', 'DBUS_SESSION_BUS_ADDRESS',
                        'AT_SPI_BUS_ADDRESS', 'XDG_CONFIG_DIRS', 'WAYLAND_DEBUG'):
                env.pop(key, None)
            for key in ('HOME', 'XDG_RUNTIME_DIR', 'XDG_CONFIG_HOME', 'XDG_CACHE_HOME',
                        'XDG_DATA_HOME', 'XDG_STATE_HOME'):
                directory = work / ("run" if key == "XDG_RUNTIME_DIR" else key.lower())
                directory.mkdir(mode=0o700)
                env[key] = str(directory)
            if fontconfig:
                env['FONTCONFIG_FILE'] = str(fontconfig)
            env.update(DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={work}/no-system-bus', GIO_USE_VFS='local',
                       MAINLINE_SHELL_LIBDIR=str(stage / libdir), MAINLINE_SHELL_MOBILE_SCALE='2',
                       MAINLINE_TEST_ROTATION_TRACE='1',
                       MAINLINE_SHELL_PROFILE='1', MAINLINE_TRACE_INPUT='1', LC_ALL='C.UTF-8',
                       WLR_RENDERER='pixman', XDG_DATA_DIRS=str(stage / 'share') + ':/usr/local/share:/usr/share')
            if trace_renderer:
                env['MAINLINE_SHELL_LIBDIR'] = str(traced_renderer_libdir(stage / libdir, work, renderer_log))
                receipt['renderer_trace'] = renderer_log.name
            if arm_replay:
                env['QEMU_RTSIG_MAP'] = '34 34 4'
            settings = Path(env['XDG_CONFIG_HOME']) / 'mainline-shell'
            settings.mkdir(mode=0o700)
            (settings / 'settings.json').write_text('{"theme":"daylight","language":2}')
            documents = Path(env['HOME']) / 'Documents'
            trip = documents / 'Trip archive'
            trip.mkdir(parents=True)
            (trip / 'Travel notes.txt').write_text('A22x QA fixture — Café Київ\n')
            (trip / 'Budget draft.txt').write_text('Budget = 25\n')
            (trip / '.draft-hidden.txt').write_text('Hidden scratch\n')
            (Path(env['HOME']) / 'Downloads').mkdir()

            startup = receipt['startup'] = {'samples': []}
            paths = None
            if trace_renderer:
                root = Path(env.get('MAINLINE_MATERIAL_ASSETS') or Path(env['MAINLINE_SHELL_LIBDIR'])/'materials')
                paths = [root/'fonts'/f'MainlineLuma-{style}.ttf' for style in ('Regular', 'Semibold')]
                if fontconfig:
                    paths.append(fontconfig)
                    for directory in ElementTree.parse(fontconfig).iterfind('dir'):
                        path = Path((directory.text or '').strip())
                        if path.is_absolute():
                            paths.append(path)
                            paths.extend(sorted(p for p in path.glob('*') if p.suffix.lower() in ('.ttf', '.otf', '.ttc')))
                startup['fonts_before_launch'] = font_paths(paths)

            began = time.monotonic()
            startup['launch_ns'] = round(began*10**9)
            deadline = began + STARTUP_LIMIT
            startup['deadline_ns'] = round(deadline*10**9)
            child = stack.enter_context(private_session([stage / 'bin' / binary, '--headless-test'], env, log))
            if paths is not None:
                def before_teardown():
                    startup['before_teardown'] = capture_boundary()
                    startup['fonts_before_teardown'] = font_paths(paths)
                stack.callback(before_teardown)
            runtime = Path(env['XDG_RUNTIME_DIR'])
            display = None
            while display is None and child.poll() is None and time.monotonic() < deadline:
                display = next((path for path in runtime.glob('ml-mobile.*/wayland-*') if path.is_socket()), None)
                if display is None:
                    time.sleep(.025)
            assert display is not None, 'private Wayland display was not available within 8 seconds'
            startup['display_ready_ns'] = time.monotonic_ns()
            env.update(XDG_RUNTIME_DIR=str(display.parent), WAYLAND_DISPLAY=display.name)

            def command(*args, timeout=5):
                return subprocess.check_output(args, env=env, timeout=timeout, text=True)

            command('wlr-randr', '--output', 'HEADLESS-1', '--custom-mode', '1080x2408@60Hz', '--scale', '2')
            sample = result / 'capture.png'
            pending = result / 'capture-pending.png'
            home_labels = ('Favoriten', 'Dateien')  # Home has no page title (the owner's reference)
            visible = None
            while child.poll() is None and time.monotonic() < deadline:
                remaining = max(.01, deadline - time.monotonic())
                observation = {'capture_begin': capture_boundary()}
                startup['samples'].append(observation)
                try:
                    screencopy(pending, env, remaining, observation)
                except subprocess.TimeoutExpired:
                    observation['capture_timeout'] = True
                    pending.unlink(missing_ok=True)
                    break
                finally:
                    observation['capture_end'] = capture_boundary()
                pending.replace(sample)
                captured = time.monotonic()
                body = body_crop(sample)
                luma = ImageStat.Stat(body).mean[0]
                observation.update(body_size=body.size, body_luma=round(luma, 2))
                if captured < deadline and body.size == (1080, 1806) and luma > 100:
                    observation['ocr_begin_ns'] = time.monotonic_ns()
                    try:
                        observation['visible'] = check_frame(sample, '01-home', home_labels)
                    except subprocess.TimeoutExpired:
                        observation['ocr_timeout'] = True
                        raise
                    finally:
                        observation['ocr_end_ns'] = time.monotonic_ns()
                    if observation['visible']:
                        visible = round((captured - began) * 1000)
                        break
                receipt['last_rejected_body_luma'] = round(luma, 2)
                time.sleep(.1)
            if visible is None:
                if sample.exists():
                    sample.replace(result / '01-home-last-capture.png')
                missing = receipt['frames'].get('01-home', {}).get('missing', home_labels)
                raise AssertionError(f'no complete German Home within {STARTUP_LIMIT}s; missing {missing}')
            receipt['first_visible_ms'] = visible
            layout_ocr = startup['layout_ocr'] = {'begin_ns': time.monotonic_ns()}
            try:
                words = subprocess.check_output(['tesseract', result / '01-home-body.png', 'stdout',
                                                 '-l', ocr_language, '--psm', '11', 'tsv'],
                                                stderr=subprocess.DEVNULL, text=True, timeout=8)
            except subprocess.TimeoutExpired:
                layout_ocr['timeout'] = True
                raise
            finally:
                layout_ocr['end_ns'] = time.monotonic_ns()
            cards = {row['text']: (int(row['left']), int(row['top']))
                     for row in csv.DictReader(words.splitlines(), delimiter='\t')
                     if row['text'] in ('Dateien', 'Browser', 'Terminal', 'Player')}
            assert len(cards) == 4, cards
            files, browser, terminal, player = (cards[name] for name in ('Dateien', 'Browser', 'Terminal', 'Player'))
            assert abs(files[1] - browser[1]) <= 24 and abs(terminal[1] - player[1]) <= 24, cards
            assert abs(files[0] - terminal[0]) <= 24 and abs(browser[0] - player[0]) <= 24, cards
            assert browser[0] - files[0] >= 288 and terminal[1] - files[1] >= 192, cards
            receipt['portrait_favorites'] = cards
            pid_path = display.parent / 'mainline-shell/shell.pid'
            receipt['renderer_pid'] = int(pid_path.read_text())
            receipt['renderer_first_submit'] = re.search(r'shell-profile submit frame=1 [^\n]*',
                                                         renderer_log.read_text())[0]

            pointer = VirtualPointer(work, env)
            stack.callback(pointer.close)

            def tap(x, y):
                pointer.send(f'move {x} {y} 540 1204')
                pointer.send('press')
                time.sleep(.08)
                pointer.send('release')

            def await_frame(name, size, phrases, *, header=None, forbidden=(), transform=None):
                requested = time.monotonic()
                state = receipt['frames'].setdefault(name, {})
                state['expected_size'] = size
                samples = []
                if transform:
                    state.update(transform=transform, samples=samples, request_begin=capture_boundary())
                    command('wlr-randr', '--output', 'HEADLESS-1', '--transform', transform)
                    state['request_end'] = capture_boundary()
                deadline = requested + FRAME_LIMIT
                consecutive = 0
                last_commit = None
                delay = 0 if transform else .25
                while child.poll() is None and time.monotonic() < deadline:
                    time.sleep(delay)
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        break
                    if transform:
                        observation = {'capture_begin': capture_boundary()}
                        samples.append(observation)
                    try:
                        if transform:
                            screencopy(pending, env, remaining, observation, rotation=True)
                        else:
                            command('grim', pending, timeout=remaining)
                    except subprocess.TimeoutExpired:
                        if transform:
                            observation['timeout'] = True
                        pending.unlink(missing_ok=True)
                        break
                    finally:
                        if transform:
                            observation['capture_end'] = capture_boundary()
                    pending.replace(sample)
                    captured = time.monotonic()
                    delay = ROTATION_SAMPLE_INTERVAL if transform else .25
                    with Image.open(sample) as image:
                        captured_size = image.size
                    state['capture_size'] = captured_size
                    if transform:
                        observation.update(elapsed_ms=round((captured - requested) * 1000), size=captured_size)
                        shot = rotation_capture_commit(log.read_text(errors='replace'), observation['screencopy_ready_ns'])
                        observation['output'] = shot
                    if captured_size != size or captured >= deadline:
                        consecutive = 0
                        continue
                    if transform:
                        with Image.open(sample) as image:
                            darkness = rotation_dark_tiles(image.convert('L'))
                        observation['dark_tiles_pct'] = darkness
                        if max(map(max, darkness)) > ROTATION_DARK_LIMIT_PCT:
                            rejected = result / f'{name}-first-partial.png'
                            if 'first_partial' not in state:
                                sample.replace(rejected)
                                state['first_partial'] = {'sample': len(samples), 'image': rejected.name}
                            consecutive = 0
                            continue
                    visible = check_frame(sample, name, phrases, header=header, forbidden=forbidden)
                    if not transform:
                        if visible:
                            return
                        if header and 'first_rejected' not in state:
                            rejected = result / f'{name}-first-rejected.png'
                            (result / f'{name}.png').replace(rejected)
                            state['first_rejected'] = {'image': rejected.name, 'ocr': state['ocr'],
                                                       'missing': state['missing'], 'unexpected': state['unexpected']}
                        continue
                    observation['visible_files'] = visible
                    frame = result / f'{name}.png'
                    # The upright preview can contain every expected label.
                    # A committed frame without rotation cover is required for settlement.
                    live = shot['cover'] == 'none' and shot['transform'] == ROTATION_TRANSFORM[transform]
                    if not (visible and live):
                        rejected = result / f'{name}-first-unsettled.png'
                        if 'first_unsettled' not in state:
                            frame.replace(rejected)
                            state['first_unsettled'] = {'sample': len(samples), 'image': rejected.name}
                        consecutive = 0
                        continue
                    if shot['commit'] == last_commit:
                        continue
                    last_commit = shot['commit']
                    observation['accepted_as_live'] = True
                    consecutive += 1
                    if consecutive == 2:
                        state['settled_ms'] = observation['elapsed_ms']
                        return
                    frame.replace(result / f'{name}-preceding.png')
                if sample.exists():
                    sample.replace(result / f'{name}-last-capture.png')
                if transform and consecutive < 2:
                    raise AssertionError(f'{name} did not present two consecutive complete Daylight '
                                         f'Files frames at {size} within {FRAME_LIMIT}s; see rotation samples')
                missing = state.get('missing', phrases)
                unexpected = state.get('unexpected', [])
                raise AssertionError(f'{name} missing {missing}, unexpected {unexpected} at {size}. '
                                     f'Last capture: {state.get("capture_size")}. '
                                     f'{ocr_language} OCR: {state.get("ocr", "no frame at expected size")!r}')

            import gi
            gi.require_version('Atspi', '2.0')
            from gi.repository import Atspi, GLib

            renderer_pid = receipt['renderer_pid']
            process_env = dict(field.split(b'=', 1) for field in
                               Path(f'/proc/{renderer_pid}/environ').read_bytes().split(b'\0') if b'=' in field)
            os.environ['DBUS_SESSION_BUS_ADDRESS'] = os.fsdecode(process_env[b'DBUS_SESSION_BUS_ADDRESS'])
            os.environ.pop('AT_SPI_BUS_ADDRESS', None)
            Atspi.init()
            desktop = Atspi.get_desktop(0)

            def dock_control(names):
                try:
                    desktop.clear_cache()
                    for index in range(desktop.get_child_count()):
                        app = desktop.get_child_at_index(index)
                        if app is None or app.get_process_id() != renderer_pid:
                            continue
                        app.clear_cache()
                        for n in range(app.get_child_count()):
                            frame = app.get_child_at_index(n)
                            frame.clear_cache()
                            for child in range(frame.get_child_count()):
                                node = frame.get_child_at_index(child)
                                if node.get_name() not in names:
                                    continue
                                state = node.get_state_set()
                                if not state.contains(Atspi.StateType.SHOWING) or not state.contains(Atspi.StateType.ENABLED):
                                    continue
                                box = node.get_extents(Atspi.CoordType.WINDOW)
                                if (box.width > 0 and box.height > 0 and 0 <= box.x < box.x + box.width <= 540
                                        and 602 <= box.y < box.y + box.height <= 1204):
                                    return box.x + box.width // 2, box.y + box.height // 2
                except (AttributeError, GLib.Error):
                    return None
                return None

            def tap_dock(*names):
                end = time.monotonic() + FRAME_LIMIT
                while time.monotonic() < end and child.poll() is None:
                    if location := dock_control(names):
                        tap(*location)
                        receipt.setdefault('dock_actions', []).append({'names': names, 'logical_xy': location})
                        return
                    time.sleep(.045)
                raise AssertionError(f'Visible dock control not found: {names}')

            tap_dock('Apps')
            # The page's title names it once: no second "Anwendungen" caption under the search.
            await_frame('02-apps', (1080, 2408), ('Anwendungen suchen',),
                        header='Apps', forbidden=('Favoriten',))
            tap_dock('Start', 'Startseite', 'Home')
            await_frame('03-home-return', (1080, 2408), ('Favoriten', 'Dateien'))
            tap((files[0] + 34) // 2, (files[1] + 8) // 2)
            files = ('Dateien', 'Persönlicher Ordner', 'Im Ordner suchen', 'Nach Name',
                     'Documents')
            await_frame('04-files', (1080, 2408), files)
            await_frame('05-files-90', (2408, 1080), files, transform='90')
            await_frame('06-files-270', (2408, 1080), files, transform='270')
            await_frame('07-files-return', (1080, 2408), files, transform='normal')
            receipt['pass'] = True
    finally:
        if 'startup' in receipt and renderer_log.exists():
            receipt['startup']['renderer_first_frame'] = first_frame_trace(renderer_log.read_text(errors='replace'))
        (result / 'receipt.json').write_text(json.dumps(receipt, indent=2, ensure_ascii=False) + '\n')


if __name__ == '__main__':
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('--stage', type=Path, required=True, help='usr directory of the extracted package')
    args.add_argument('--artifacts', type=Path, required=True)
    args.add_argument('--arm-replay', action='store_true', help='use the ARM64 .deb QEMU replay stage and library paths')
    args.add_argument('--fontconfig', type=Path, help='Fontconfig file matching the ARM64 sysroot for replay')
    args.add_argument('--trace-renderer', action='store_true',
                      help='Record the shell UI Wayland protocol and byte offsets around rotations and screencopies')
    options = args.parse_args()
    if options.arm_replay and options.fontconfig is None:
        args.error('--arm-replay requires --fontconfig for the staged ARM64 runtime')
    run(options.stage.resolve(), options.artifacts.resolve(), options.arm_replay,
        options.fontconfig.resolve(strict=True) if options.fontconfig else None, options.trace_renderer)
