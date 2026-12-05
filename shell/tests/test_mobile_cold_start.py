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

from PIL import Image, ImageStat

from test_sway_session import VirtualPointer


STARTUP_LIMIT = 8
FRAME_LIMIT = 8
ROTATION_SAMPLE_INTERVAL = .15
ROTATION_DARK_LIMIT_PCT = 15
COPY_READY = re.compile(r'zwlr_screencopy_frame_v1#\d+\.ready\((\d+), (\d+), (\d+)\)')


def screencopy_ready_ns(trace):
    ready = COPY_READY.search(trace)
    assert ready, ('missing screencopy timestamp', trace)
    hi, lo, ns = map(int, ready.groups())
    return ((hi << 32) | lo) * 10**9 + ns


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
        with tempfile.TemporaryDirectory(prefix='ml-cold.', dir='/tmp') as tmp, ExitStack() as stack:
            work = Path(tmp)
            env = dict(os.environ)
            for key in ('WAYLAND_DISPLAY', 'WAYLAND_SOCKET', 'DISPLAY', 'SWAYSOCK', 'DBUS_SESSION_BUS_ADDRESS',
                        'AT_SPI_BUS_ADDRESS', 'XDG_CONFIG_DIRS', 'WAYLAND_DEBUG'):
                env.pop(key, None)
            for key in ('HOME', 'XDG_RUNTIME_DIR', 'XDG_CONFIG_HOME', 'XDG_CACHE_HOME',
                        'XDG_DATA_HOME', 'XDG_STATE_HOME'):
                directory = work / key.lower()
                directory.mkdir(mode=0o700)
                env[key] = str(directory)
            if fontconfig:
                env['FONTCONFIG_FILE'] = str(fontconfig)
            env.update(DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={work}/no-system-bus', GIO_USE_VFS='local',
                       MAINLINE_SHELL_LIBDIR=str(stage / libdir), MAINLINE_SHELL_MOBILE_SCALE='2',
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

            began = time.monotonic()
            deadline = began + STARTUP_LIMIT
            child = stack.enter_context(private_session([stage / 'bin' / binary, '--headless-test'], env, log))
            runtime = Path(env['XDG_RUNTIME_DIR'])
            display = None
            while display is None and child.poll() is None and time.monotonic() < deadline:
                display = next((path for path in runtime.glob('ml-mobile.*/wayland-*') if path.is_socket()), None)
                if display is None:
                    time.sleep(.025)
            assert display is not None, 'private Wayland display was not available within 8 seconds'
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
                try:
                    command('grim', pending, timeout=remaining)
                except subprocess.TimeoutExpired:
                    pending.unlink(missing_ok=True)
                    break
                pending.replace(sample)
                captured = time.monotonic()
                body = body_crop(sample)
                luma = ImageStat.Stat(body).mean[0]
                if (captured < deadline and body.size == (1080, 1806) and luma > 100
                        and check_frame(sample, '01-home', home_labels)):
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
            words = subprocess.check_output(['tesseract', result / '01-home-body.png', 'stdout',
                                             '-l', ocr_language, '--psm', '11', 'tsv'],
                                            stderr=subprocess.DEVNULL, text=True, timeout=8)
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
                        if transform and trace_renderer:
                            copy = subprocess.run(['grim', pending], env=dict(env, WAYLAND_DEBUG='client'),
                                                  capture_output=True, text=True, timeout=remaining, check=True)
                            observation['screencopy_ready_ns'] = screencopy_ready_ns(copy.stderr)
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
                    if not visible:
                        # The compositor can show the full old portrait
                        # buffer sideways before the landscape repaint.
                        rejected = result / f'{name}-first-unsettled.png'
                        if 'first_unsettled' not in state:
                            frame.replace(rejected)
                            state['first_unsettled'] = {'sample': len(samples), 'image': rejected.name}
                        consecutive = 0
                        continue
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

            # The bar: Home at its left end, Apps at its right, the open applications between them.
            tap(472, 1150)
            # The page's title names it once: no second "Anwendungen" caption under the search.
            await_frame('02-apps', (1080, 2408), ('Anwendungen suchen',),
                        header='Apps', forbidden=('Favoriten',))
            tap(68, 1150)
            await_frame('03-home-return', (1080, 2408), ('Favoriten', 'Dateien'))
            tap(95, 450)  # the full-width Files tile below the clock card, the search and the Favorites heading
            files = ('Dateien', 'Persönlicher Ordner', 'Im Ordner suchen', 'Nach Name',
                     'Documents')
            await_frame('04-files', (1080, 2408), files)
            await_frame('05-files-90', (2408, 1080), files, transform='90')
            await_frame('06-files-270', (2408, 1080), files, transform='270')
            await_frame('07-files-return', (1080, 2408), files, transform='normal')
            receipt['pass'] = True
    finally:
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
