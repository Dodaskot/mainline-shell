#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise a real Chromium page in the private native mobile compositor."""
import argparse
from contextlib import ExitStack
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import select
import signal
import subprocess
import tempfile
import threading
import time
from urllib.parse import parse_qs, urlsplit

import gi
from PIL import Image, ImageStat

gi.require_version('Atspi', '2.0')
from gi.repository import Atspi, GLib

from test_desktop_fractional_scale import ID, committed_buffers
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import ROOT, VirtualPointer, wait_for
import sys
sys.path.insert(0, str(ROOT / 'shell'))
import web_session  # noqa: E402


PAGES = {
    '/': ('Fixture start', '#1266a4', '<a href="/article">Continue</a>'
          '<section id="surface" style="background:#d51984"><button onclick="toggleFullscreen()">'
          'Toggle fullscreen</button></section>'),
    '/article': ('Fixture article', '#327844', '<input aria-label="Note">'
                 '<a href="/reference" target="_blank">Reference</a>'),
    '/reference': ('Fixture reference', '#a65432', '<a href="/file">Download file</a>'),
}
PAYLOAD = 'Документ WebKit\n'.encode()

DENSITY_PROBE = """
<style>
#surface:fullscreen {
    background: linear-gradient(to right, #ed3030 0 50%, #30dcf0 50% 100%) !important;
}
#dpi-raster { position: absolute; left: 40px; top: 104px; width: 96px; height: 24px; pointer-events: none }
</style>
<canvas id="dpi-raster"></canvas>
<script>
function paintRaster() {
    const canvas = document.querySelector('#dpi-raster');
    const width = Math.round(96 * devicePixelRatio), height = Math.round(24 * devicePixelRatio);
    if (canvas.width === width && canvas.height === height) return;
    canvas.width = width;
    canvas.height = height;
    const pixels = canvas.getContext('2d');
    for (let x = 0; x < width; x++) {
        pixels.fillStyle = x % 2 ? '#fff' : '#000';
        pixels.fillRect(x, 0, 1, height);
    }
}
paintRaster();
setInterval(paintRaster, 80);
</script>
"""

VIDEO_PAGE = """<!doctype html>
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Fixture video</title>
<style>
body { margin: 0; background: #1266a4 }
a, button { box-sizing: border-box; display: block; width: 60%; height: 48px; color: #161616; background: #fff }
#player:fullscreen { display: grid; place-items: center; background: black }
#player:fullscreen video { width: 100%; height: 100%; object-fit: contain }
</style>
<a href="/article">Continue</a>
<button id="play">Play clip</button>
<button id="container">Fullscreen container</button>
<button id="element">Fullscreen element</button>
<div id="player"><video id="clip" muted playsinline preload="auto" width="160" height="90" src="/fixture.mp4"></video></div>
<button id="hide" style="position:absolute;top:306px;left:2px">Hide video</button>
<script>
const video = document.querySelector('#clip');
const second = document.querySelector('#second');
let error = '';
function report() {
    fetch('/metrics?' + new URLSearchParams({
        page: location.pathname, width: innerWidth, height: innerHeight,
        fullscreen: !!document.fullscreenElement, target: document.fullscreenElement?.localName || '',
        time: video.currentTime, vw: video.videoWidth, vh: video.videoHeight,
        ready: video.readyState, paused: video.paused, error,
        secondTime: second?.currentTime || 0, secondPaused: second?.paused ?? true
    }));
}
function failed(reason) { error = reason.name; report(); }
document.querySelector('#play').onclick = () => {
    for (const clip of second ? [video, second] : [video]) {
        if (clip.paused) clip.play().catch(failed);
        else clip.pause();
    }
};
document.querySelector('#container').onclick = () => video.parentElement.requestFullscreen().catch(failed);
document.querySelector('#element').onclick = () => video.requestFullscreen().catch(failed);
document.querySelector('#hide').onclick = () => { video.style.visibility = 'hidden'; report(); };
for (const event of ['fullscreenchange', 'resize', 'pageshow'])
    addEventListener(event, report);
video.addEventListener('timeupdate', report);
setInterval(report, 180);
report();
</script>"""


def video_fixture(path, duration=20):
    subprocess.run([
        'ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'color=red:s=320x180:r=18:d=4',
        '-f', 'lavfi', '-i', f'color=blue:s=320x180:r=18:d={duration - 4}',
        '-filter_complex', '[0:v][1:v]concat=n=2:v=1:a=0', '-c:v', 'libx264', '-threads', '1',
        '-profile:v', 'baseline', '-pix_fmt', 'yuv420p', '-movflags', '+faststart', path,
    ], check=True, timeout=20)
    return path.read_bytes()


class Site(BaseHTTPRequestHandler):
    def do_GET(self):
        url = urlsplit(self.path)
        self.server.requests.append(url.path)
        if url.path == '/metrics':
            self.server.views.append(parse_qs(url.query))
            self.send_response(204)
            self.end_headers()
            return
        if url.path == '/fixture.mp4' and self.server.video:
            self.send_clip()
            return
        if url.path == '/' and self.server.video:
            self.send_response(200)
            self.send_header('Content-type', 'text/html; charset=utf-8')
            self.send_header('Cache-Control', 'no-store')
            self.end_headers()
            page = VIDEO_PAGE
            if self.server.idle_video == 'parallel':
                page = page.replace('</video></div>',
                                    '</video><video id="second" muted playsinline preload="auto"'
                                    ' width="160" height="90" src="/fixture.mp4"></video></div>')
            self.wfile.write(page.encode())
            return
        if url.path == '/file':
            self.send_response(200)
            self.send_header('Content-type', 'application/octet-stream')
            self.send_header('Content-Disposition', 'attachment; filename="Fixture.txt"')
            self.send_header('Content-Length', str(len(PAYLOAD)))
            self.end_headers()
            self.wfile.write(PAYLOAD)
            return
        if url.path not in PAGES:
            self.send_error(404)
            return
        title, color, body = PAGES[url.path]
        if self.server.output_density and url.path == '/':
            body += DENSITY_PROBE
        if url.path == '/article' and self.server.clipboard:
            body = ('<input aria-label="Note"><input id="second" aria-label="Second field">'
                    '<input id="password" type="password" aria-label="Synthetic password">'
                    '<a href="/reference">Reference</a>')
        html = (f'<!doctype html><meta name="viewport" content="width=device-width, initial-scale=1">'
                f'<title>{title}</title><style>body{{margin:0;background:{color}}}'
                f'a,input,button{{box-sizing:border-box;display:block;width:60%;height:48px;color:#161616;background:#fff}}'
                f'#surface:fullscreen button{{position:absolute;left:100px;top:76px}}'
                f'</style>{body}<script>'
                'function toggleFullscreen(){if(document.fullscreenElement) document.exitFullscreen();'
                'else document.querySelector("#surface").requestFullscreen();}'
                'function report() {const note=document.querySelector("input");'
                'const other=document.querySelector("#second"), secret=document.querySelector("#password");'
                'fetch("/metrics?"+new URLSearchParams({page:location.pathname,width:innerWidth,height:innerHeight,'
                'dpr:devicePixelRatio,fullscreen:!!document.fullscreenElement,value:note?note.value:"",cookie:document.cookie,'
                'other:other?.value||"",passwordMatch:secret?.value==="masked-test-clipboard",'
                'focus:document.activeElement?.getAttribute("aria-label")||""}));}'
                'addEventListener("fullscreenchange", report);'
                'addEventListener("resize", report); addEventListener("input", report);'
                'addEventListener("focusin", report); addEventListener("click", report);'
                'addEventListener("pageshow", report);'
                + ('setInterval(report,160);' if self.server.output_density else '')
                + 'report();</script>')
        self.send_response(200)
        self.send_header('Content-type', 'text/html; charset=utf-8')
        self.send_header('Cache-Control', 'no-store')
        if self.server.requests.count('/') == 1 and url.path == '/':
            self.send_header('Set-Cookie', 'ml_fixture=present; Path=/')
        self.end_headers()
        self.wfile.write(html.encode())

    def send_clip(self):
        clip = self.server.video
        requested_range = self.headers.get('Range')
        start, end = 0, len(clip) - 1
        if requested_range:
            match = re.fullmatch(r'bytes=(\d+)-(\d*)', requested_range)
            if not match:
                self.send_error(416)
                return
            start = int(match[1])
            end = min(end, int(match[2])) if match[2] else end
            if end < start:
                self.send_error(416)
                return
        self.send_response(206 if requested_range else 200)
        self.send_header('Content-Type', 'video/mp4')
        self.send_header('Content-Length', str(end - start + 1))
        self.send_header('Accept-Ranges', 'bytes')
        if requested_range:
            self.send_header('Content-Range', f'bytes {start}-{end}/{len(clip)}')
        self.end_headers()
        try:
            self.wfile.write(clip[start:end + 1])
        except (BrokenPipeError, ConnectionResetError):
            pass


def run_browser(stage, result, cpu, allow_sandbox_fallback=False, video=False, clipboard=False, direct_profile=False,
                output_density=False, idle_video=None):
    video = video or idle_video is not None
    with tempfile.TemporaryDirectory(prefix='ml-browser.', dir='/tmp') as tmp, ExitStack() as stack:
        work = Path(tmp)
        server = stack.enter_context(ThreadingHTTPServer(('127.0.0.1', 0), Site))
        server.requests, server.views = [], []
        duration = 36 if idle_video == 'parallel' else 25 if idle_video else 20
        server.video = video_fixture(work / 'fixture.mp4', duration) if video else None
        server.idle_video = idle_video
        server.clipboard = clipboard
        server.output_density = output_density
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        stack.callback(server.shutdown)
        env = os.environ.copy()
        for key in ('WAYLAND_DISPLAY', 'WAYLAND_SOCKET', 'DISPLAY', 'SWAYSOCK', 'DBUS_SESSION_BUS_ADDRESS'):
            env.pop(key, None)
        for key in ('HOME', 'XDG_RUNTIME_DIR', 'XDG_CONFIG_HOME', 'XDG_CACHE_HOME', 'XDG_DATA_HOME'):
            directory = work / key.lower()
            directory.mkdir(mode=0o700)
            env[key] = str(directory)
        env.update(MAINLINE_SHELL_LIBDIR=str(stage / 'lib/mainline-shell'), MAINLINE_SHELL_MOBILE_SCALE='2',
                   LANG='C.UTF-8', LC_ALL='C.UTF-8', GIO_USE_VFS='local', GDK_BACKEND='wayland',
                   DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={work}/absent-system', GTK_USE_PORTAL='0',
               MAINLINE_SHELL_BROWSER_HOST_RULES='MAP * ~NOTFOUND, EXCLUDE 127.0.0.1')
        if cpu:
            env['MAINLINE_SHELL_GPU'] = str(work / 'absent-gles')
        if idle_video:
            env['MAINLINE_TEST_IDLE_SECONDS'] = '8'
        if output_density or idle_video:
            env.update(WAYLAND_DEBUG='client', MAINLINE_SHELL_PROFILE='1')
        downloads = Path(env['HOME']) / 'Received over Browser'
        (Path(env['XDG_CONFIG_HOME']) / 'user-dirs.dirs').write_text('XDG_DOWNLOAD_DIR="$HOME/Received over Browser"\n')
        settings = Path(env['XDG_CONFIG_HOME']) / 'mainline-shell'
        settings.mkdir(mode=0o700)
        (settings / 'settings.json').write_text(json.dumps({'theme': 'daylight', 'effects': 2, 'language': 0}))
        lib = stage / 'lib/mainline-shell'
        if video or direct_profile:
            # Exercise the direct Browser profile on an isolated outer
            # compositor with its own session bus and no host system bus.
            env.update(MAINLINE_SHELL_SESSION_PROFILE='mobile', MAINLINE_SHELL_NESTED='0')
            bus_log = result / 'session-bus.log'
            bus = stack.enter_context(process(['dbus-daemon', '--session', '--nofork', '--print-address=1',
                                               f'--address=unix:path={work}/session.bus'], env, bus_log))
            env['DBUS_SESSION_BUS_ADDRESS'] = wait_for(
                lambda: next((line for line in bus_log.read_text().splitlines() if line.startswith('unix:')), None),
                'private D-Bus address', bus)
            command = [lib / 'mainline-compositor', '--headless-test', '--', lib / 'mobile-session-start']
            socket_pattern = 'wayland-*'
        else:
            command = [stage / 'bin/mainline-shell-mobile', '--headless-test']
            socket_pattern = 'ml-mobile.*/wayland-*'
        trace = result / 'session.log'
        session = stack.enter_context(process(command, env, trace))
        if output_density or idle_video:
            env.pop('WAYLAND_DEBUG')
        runtime = Path(env['XDG_RUNTIME_DIR'])
        display = wait_for(lambda: next((path for path in runtime.glob(socket_pattern) if path.is_socket()), None),
                           'private mobile Wayland display', session)
        env.update(XDG_RUNTIME_DIR=str(display.parent), WAYLAND_DISPLAY=display.name)
        state_dir = display.parent / 'mainline-shell'
        renderer = wait_for(lambda: int((state_dir / 'shell.pid').read_text()) if (state_dir / 'shell.pid').exists() else None,
                            'mobile renderer', session)
        prefix = b'DBUS_SESSION_BUS_ADDRESS='
        process_env = Path(f'/proc/{renderer}/environ').read_bytes().split(b'\0')
        os.environ.pop('AT_SPI_BUS_ADDRESS', None)
        os.environ['DBUS_SESSION_BUS_ADDRESS'] = os.fsdecode(next(x[len(prefix):] for x in process_env if x.startswith(prefix)))
        Atspi.init()
        stack.callback(Atspi.exit)
        if not cpu:
            wait_for(lambda: 'glass on the GPU:' in (result / 'session.log').read_text(),
                     'live GPU glass profile', session, 28)
        control = stage / 'lib/mainline-shell/mainline-desktop-control'
        modes = stage / 'lib/mainline-shell/mainline-shell-output-modes'

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=6)

        def state():
            return json.loads(run(control, 'state'))

        def output():
            return state()['outputs'][0]

        def frame(label):
            path = result / (label + '.png')
            run('grim', path)
            (result / (label + '.state.json')).write_text(json.dumps(state(), indent=2))
            return path

        def children(node):
            node.clear_cache()
            for index in range(node.get_child_count()):
                if child := node.get_child_at_index(index):
                    yield child

        def search(node, name, role):
            if node.get_name() == name and (not role or node.get_role() == role):
                flags = node.get_state_set()
                if flags.contains(Atspi.StateType.SHOWING) and flags.contains(Atspi.StateType.ENABLED):
                    yield node
            for child in children(node):
                yield from search(child, name, role)

        def controls(name, role=None):
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                for app in children(Atspi.get_desktop(0)):
                    if app.get_process_id() == renderer:
                        return list(search(app, name, role))
            except GLib.Error:
                pass
            return []

        def find(name, role=None, last=False):
            return wait_for(lambda: (nodes := controls(name, role)) and nodes[-1 if last else 0], name, session)

        def click(x, y, hold=0):
            rect = output()['rect']
            pointer.send(f'move {x} {y} {rect["width"]} {rect["height"]}')
            pointer.send('press')
            if hold:
                time.sleep(hold)
            pointer.send('release')

        def control_rect(name, last=False):
            nodes = controls(name)
            return nodes[-1 if last else 0].get_extents(Atspi.CoordType.WINDOW) if nodes else None

        def click_control(name, *, last=False, height=None, minimum=None, hold=0):
            def ready():
                rect = control_rect(name, last)
                if rect and minimum is not None:
                    return rect if rect.height >= minimum and rect.width >= minimum else None
                return rect if rect and (height is None or rect.height == height and rect.width >= height) else None
            target = name if height is None and minimum is None else f'{name} with a {height or minimum} lp target'
            try:
                rect = wait_for(ready, target, session)
            except RuntimeError as error:
                rect = control_rect(name, last)
                actual = (rect.x, rect.y, rect.width, rect.height) if rect else None
                raise RuntimeError(f'{error}; {name} is at {actual}') from error
            click(rect.x + rect.width//2, rect.y + rect.height//2, hold)

        def resize(width, height):
            run('wlr-randr', '--output', output()['name'], '--custom-mode',
                f'{width*2}x{height*2}@60Hz', '--transform', 'normal', '--scale', '2')
            wait_for(lambda: (output()['rect']['width'], output()['rect']['height']) == (width, height),
                     f'surface {width}×{height}', session)

        def rotate(angle):
            run(modes, '--transform', output()['name'], angle)
            wait_for(lambda: output()['transform'] == ('normal' if angle == '0' else angle),
                     f'transform {angle}', session)

        def probe(url, width=None, value=None):
            return next((row for row in reversed(server.views) if row.get('page') == [url]
                         and (not width or int(row['width'][0]) == width)
                         and (value is None or row.get('value') == [value])), None)

        def web_frame(label, color, settled=False):
            with Image.open(frame(label)) as image:
                pixels = image.convert('RGB')
                if settled:
                    # A CSS resize notification can precede the shell's new
                    # Wayland layer buffer. Sample the full intended viewport.
                    probes = ((pixels.width//2, pixels.height*4//5),
                              (pixels.width*9//10, pixels.height*3//5))
                    return all(pixels.getpixel(point) == color for point in probes)
                return any(rgb == color and count > image.width*image.height//4
                           for count, rgb in pixels.getcolors(image.width*image.height))

        def press(code, mods=0):
            for message in (f'm {mods} 0', f'k {code} 1', f'k {code} 0', 'm 0 0'):
                keyboard.stdin.write(message + '\n')
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == 'ok'

        def type_address(value):
            ascii_keys = {digit: (2 + offset, 0) for offset, digit in enumerate('1234567890')}
            ascii_keys.update({'h': (35, 0), 't': (20, 0), 'p': (25, 0), ':': (39, 1), '/': (53, 0), '.': (52, 0)})
            for part in value:
                press(*ascii_keys[part])

        def text_expected(value):
            nodes = controls('Search or type an address', Atspi.Role.ENTRY)
            return nodes and Atspi.Text.get_text(nodes[0], 0, -1) == value

        if output_density:
            resize(400, 640)
        else:
            resize(390, 630)
        pointer = VirtualPointer(work, env)
        stack.callback(pointer.close)
        keyboard = stack.enter_context(subprocess.Popen([build_input(work)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == 'ready'
        if output_density:
            assert find('Browser').do_action(0)
            find('Wikipedia')
            assert find('Search or type an address', last=True).do_action(0)
            entry = find('Search or type an address', Atspi.Role.ENTRY)
            address = f'http://127.0.0.1:{server.server_port}/'
            assert Atspi.EditableText.set_text_contents(entry, address)
            wait_for(lambda: text_expected(address), 'literal loopback URL', session)
            click_control('Enter', minimum=48)

            def set_density(percentage):
                scale = percentage / 100
                size = (round(400 * scale), round(640 * scale))
                run('wlr-randr', '--output', output()['name'], '--scale', str(scale),
                    '--custom-mode', f'{size[0]}x{size[1]}@60Hz')

                def committed_density():
                    log = trace.read_text()
                    layer = re.search(r'\.get_layer_surface\(new id zwlr_layer_surface_v1' + ID
                                      + r', (wl_surface' + ID + r'), [^\n]*"mainline-shell"\)', log)
                    frames = committed_buffers(log, layer[1]) if layer else []
                    expected = {'shm': size, 'buffer_scale': 1, 'preferred_scale': round(120 * scale),
                                'destination': (400, 640)}
                    return expected if frames and frames[-1] == expected else None

                return wait_for(committed_density, f'Browser layer at {percentage}%', session)

            def sample_page(label, percentage, css, fullscreen):
                ratio = percentage / 100
                expected_size = (round(400 * ratio), round(640 * ratio))

                def metrics():
                    return next((row for row in reversed(server.views)
                                 if row.get('page') == ['/'] and row.get('fullscreen') == [str(fullscreen).lower()]
                                 and tuple(int(row[key][0]) for key in ('width', 'height')) == css
                                 and abs(float(row['dpr'][0]) - ratio) < .006), None)

                props = wait_for(metrics, f'Chromium CSS viewport at {percentage}%', session, 22)

                def page_pixels():
                    with Image.open(frame(label)) as capture:
                        if capture.size != expected_size:
                            return None
                        image = capture.convert('RGB')
                    if fullscreen:
                        red = image.getpixel((round(83 * ratio), round(44 * ratio)))
                        cyan = image.getpixel((round(322 * ratio), round(44 * ratio)))
                        return image if red == (237, 48, 48) and cyan == (48, 220, 240) else None
                    # The 96 CSS px strip contains alternating one-device-pixel columns.
                    start_x, stop_x = round(53 * ratio), round(155 * ratio)
                    goal = round(96 * ratio)
                    for y in range(round(125 * ratio), round(265 * ratio)):
                        previous, length = None, 0
                        for x in range(start_x, stop_x):
                            pixel = image.getpixel((x, y))
                            if pixel not in ((0, 0, 0), (255, 255, 255)):
                                previous, length = None, 0
                                continue
                            length = length + 1 if previous is not None and previous != pixel else 1
                            previous = pixel
                            if length == goal:
                                return goal
                    return None

                return float(props['dpr'][0]), wait_for(page_pixels, f'painted {label}', session)

            receipts = {'page': [], 'fullscreen': []}
            receipt = result / 'density-receipt.json'
            for index, percentage in enumerate((200, 125, 150, 100, 200)):
                buffer = set_density(percentage)
                dpr, stripes = sample_page(f'page-{index}-{percentage}', percentage, (368, 520), False)
                receipts['page'].append({'percentage': percentage, 'buffer': buffer, 'dpr': dpr, 'stripes': stripes})
            receipt.write_text(json.dumps(receipts, indent=2))

            if not cpu:
                click(72, 172)
                exit_control = find('Exit full screen').get_extents(Atspi.CoordType.WINDOW)
                assert (exit_control.x, exit_control.y, exit_control.width, exit_control.height) == (16, 16, 48, 48)
                for percentage in (100, 125, 150, 200):
                    buffer = set_density(percentage)
                    label = f'fullscreen-{percentage}'
                    sample_page(label, percentage, (400, 640), True)
                    # Repaint chrome with the new page raster and wait for its GLES presentation.
                    start = trace.stat().st_size
                    pointer.send('move 302 295 400 640')

                    def presented_glass():
                        log = trace.read_bytes()[start:].decode(errors='replace')
                        frames = set(re.findall(r'^shell-profile glass frame=(\d+) ', log, re.M))
                        return frames.intersection(re.findall(r'^shell-profile presented frame=(\d+) ', log, re.M))

                    wait_for(presented_glass, 'fullscreen GLES chrome presentation', session)
                    dpr, image = sample_page(label, percentage, (400, 640), True)
                    ratio = percentage / 100
                    patch = tuple(round(v * ratio) for v in (49, 37, 56, 44))
                    red, green, blue = ImageStat.Stat(image.crop(patch)).mean
                    receipts['fullscreen'].append({'percentage': percentage, 'buffer': buffer,
                                                   'dpr': dpr, 'red_side_rgb': [red, green, blue]})
                    receipt.write_text(json.dumps(receipts, indent=2))
                    assert red - blue > 35, (percentage, red, green, blue)
                click_control('Exit full screen', height=48)
                sample_page('fullscreen-restored', 200, (368, 520), False)
            return
        click_control('Browser')
        find('Wikipedia')
        time.sleep(.36)
        frame('01-start')
        # One axis for the start page: its search field and shortcut grid run from
        # the toolbar's left key to its right one, with equal margins at both edges.
        width = output()['rect']['width']
        back, menu = control_rect('Back'), control_rect('Browser menu')
        field = control_rect('Search or type an address', last=True)
        tiles = {name: control_rect(name) for name in ('YouTube', 'Wikipedia', 'GitHub', 'Google')}
        assert back.x == field.x == tiles['YouTube'].x == tiles['GitHub'].x == width - menu.x - menu.width, (back.x, field.x)
        for edge in (field, tiles['Wikipedia'], tiles['Google']):
            assert edge.x + edge.width == menu.x + menu.width, (edge.x, edge.width, menu.x, menu.width)
        assert len({tile.width for tile in tiles.values()}) == 1 and tiles['YouTube'].y == tiles['Wikipedia'].y
        # Before the first visit the Browser has no most visited site to show, and shows none.
        site = f'127.0.0.1:{server.server_port}'
        top_sites = Path(env['XDG_DATA_HOME']) / 'mainline-shell/browser/top-sites.json'
        assert not top_sites.exists() and not controls(site)
        click_control('Search or type an address', last=True, height=48)
        find('Search or type an address', Atspi.Role.ENTRY)
        find('Enter')
        type_address('http://127')
        try:
            wait_for(lambda: text_expected('http://127'), 'first address fragment', session)
        except RuntimeError as error:
            nodes = controls('Search or type an address', Atspi.Role.ENTRY)
            draft = Atspi.Text.get_text(nodes[0], 0, -1) if nodes else None
            frame('02-address-timeout')
            raise RuntimeError(f'{error}; actual address draft: {draft!r}') from error
        frame('02-address-portrait')
        rotate('90')
        wait_for(lambda: text_expected('http://127'), 'address after rotation 90°', session)
        wait_for(lambda: (key := find('.').get_extents(Atspi.CoordType.WINDOW)).x > 310 and key.y + key.height <= 390,
                 'address keyboard moved to landscape side', session)
        frame('03-address-landscape')
        click_control('.')
        url = f'http://127.0.0.1:{server.server_port}/'
        type_address(f'0.0.1:{server.server_port}/')
        wait_for(lambda: text_expected(url), 'address including inline dot', session)
        rotate('270')
        wait_for(lambda: text_expected(url), 'address after rotation 270°', session)
        frame('04-address-landscape-270')
        click_control('Enter', minimum=48)  # a key of the Recovery's keyboard: every row one height, a full target
        def loaded_or_blocked():
            if loaded := probe('/', 598):
                return 'webview', loaded
            if allow_sandbox_fallback and '[recovery-ui:web-exit] code=78' in (result / 'session.log').read_text():
                return 'sandbox-denial', None

        try:
            coverage, landscape = wait_for(loaded_or_blocked, 'real landscape CSS viewport or reported sandbox denial', session, 16)
        except RuntimeError as error:
            frame('05-viewport-timeout')
            print((result / 'session.log').read_text()[-12000:], flush=True)
            raise RuntimeError(f'{error}; loopback requests: {server.requests!r}; page metrics: {server.views!r}') from error
        if coverage == 'sandbox-denial':
            assert not server.requests, server.requests
            find('Try again')
            find('Open in system browser')
            frame('05-sandbox-fallback')
            print(json.dumps({'coverage': coverage, 'system_browser_action': True, 'loopback_requests': []}))
            return
        wait_for(lambda: web_frame('05-page-landscape', (18, 102, 164), settled=True),
                 'visible WebKit page throughout landscape', session, 16)
        rotate('0')
        portrait = wait_for(lambda: probe('/', 358), 'real portrait CSS viewport', session)
        wait_for(lambda: web_frame('05b-page-portrait', (18, 102, 164), settled=True),
                 'painted full portrait viewport', session)
        if clipboard:
            click(72, 124)
            wait_for(lambda: probe('/article', 358), 'focused browser clipboard fixture', session)
            wait_for(lambda: web_frame('clipboard-form', (50, 120, 68), settled=True),
                     'clipboard form painted', session)
            mapped = any(path.is_socket() for path in Path(env['XDG_RUNTIME_DIR']).glob('mainline-web.*/mainline-web'))
            # Chromium always draws on the session's own off-screen display, never the outer one.
            assert mapped, 'The browser is not on its private display'
            assert not state()['windows'], state()['windows']

            def field(name, value, since=0):
                return next((row for row in reversed(server.views[since:])
                             if row.get('page') == ['/article'] and row.get(name, ['']) == [value]), None)

            def painted_text(label, y):
                # The input event can arrive before WebKit's new pixels are
                # submitted. Require ink within the field beyond a lone caret.
                with Image.open(frame(label)) as capture:
                    scale = capture.width / 390
                    region = capture.convert('RGB').crop(tuple(round(v * scale) for v in (40, y - 16, 185, y + 16)))
                    return sum(count for count, rgb in region.getcolors(region.width * region.height)
                               if max(rgb) < 100) > 40 * scale * scale

            def offer(text, name):
                trace = result / (name + '.log')
                owner = stack.enter_context(process(['wl-copy', '--foreground', '--type', 'text/plain', text],
                                                    dict(env, WAYLAND_DEBUG='client'), trace))

                def available():
                    # Check the sender's protocol request without launching
                    # a second temporary Wayland clipboard toplevel.
                    return owner.poll() is None and '.set_selection(' in trace.read_text() and not state()['windows']

                wait_for(available, 'external Wayland clipboard offer', session)
                return owner, available

            def focus_at(y, label):
                last_click = 0
                since = len(server.views)

                def focused():
                    nonlocal last_click
                    if field('focus', label, since):
                        return True
                    t = time.monotonic()
                    if t - last_click >= .3:
                        # The small wl-copy surface may return mobile Shell
                        # to Home when it unmaps. Follow the actual route.
                        if controls('Browser'):
                            click_control('Browser')
                        elif web_frame('clipboard-form-focused', (50, 120, 68), settled=True):
                            click(72, y)
                        last_click = t
                    return False

                wait_for(focused, f'Web focus on {label}', session)

            unicode = 'Київ Café 𝄞'
            delayed_text = 'the delayed selection must stay out'
            replacement = 'current selection'
            offer(unicode, 'clipboard-unicode-owner')
            focus_at(124, 'Note')
            press(47, 4)
            wait_for(lambda: field('value', unicode), 'external UTF-8 clipboard in focused form', session)
            wait_for(lambda: painted_text('clipboard-unicode-inserted', 124), 'painted Unicode input', session)

            offer('masked-test-clipboard', 'clipboard-password-owner')
            focus_at(220, 'Synthetic password')
            press(47, 4)
            wait_for(lambda: field('passwordMatch', 'true'), 'explicit paste into synthetic masked web field', session)
            wait_for(lambda: painted_text('clipboard-masked-input', 220), 'painted password field', session)

            def slow_offer(name):
                owner, _ = offer(delayed_text, name)
                focus_at(124, 'Note')
                owner.send_signal(signal.SIGSTOP)
                stack.callback(lambda: owner.poll() is None and owner.send_signal(signal.SIGCONT))
                press(47, 4)
                time.sleep(.25)  # The old source has not yet written to the offered pipe.
                return owner

            old = slow_offer('clipboard-focus-owner')
            focus_at(172, 'Second field')
            press(35)  # 'h' confirms that the new field really has focus.
            wait_for(lambda: field('other', 'h'), 'focused second field while paste is in flight', session)
            since = len(server.views)
            old.send_signal(signal.SIGCONT)
            time.sleep(.4)
            assert not any(delayed_text in text for row in server.views[since:]
                           for slot in ('value', 'other') for text in row.get(slot, ()))

            old = slow_offer('clipboard-replaced-owner')
            _, active_offer = offer(replacement, 'clipboard-current-owner')
            since = len(server.views)
            if old.poll() is None:
                old.send_signal(signal.SIGCONT)
            time.sleep(.4)
            assert active_offer()
            assert not any(value in text for row in server.views[since:] for slot in ('value', 'other')
                           for text in row.get(slot, ()) for value in (delayed_text, replacement))

            focus_at(172, 'Second field')
            press(47, 4)
            wait_for(lambda: field('other', 'h' + replacement), 'explicit paste of the new offer', session)
            wait_for(lambda: painted_text('clipboard-replacement-inserted', 172),
                     'painted text from replacement offer', session)

            press(38, 4)  # Ctrl+L enters Shell's address field.
            time.sleep(.2)
            address_entry = find('Search or type an address', Atspi.Role.ENTRY)
            before = Atspi.Text.get_text(address_entry, 0, -1)
            since = len(server.views)
            press(47, 4)
            time.sleep(.35)
            after = Atspi.Text.get_text(find('Search or type an address', Atspi.Role.ENTRY), 0, -1)
            assert after == before, (before, after)
            assert not any(row.get('other') == ['h' + replacement * 2] for row in server.views[since:])
            frame('clipboard-address-isolation')
            (result / 'clipboard-receipt.json').write_text(json.dumps({
                'helper_mapped': mapped, 'unicode_form': True, 'masked_form': True,
                'stale_focus_ignored': True, 'replaced_offer_ignored': True, 'address_unchanged': True,
                'observations': server.views,
            }, indent=2))
            return

        if video:
            private_display = wait_for(
                lambda: next((path for path in runtime.glob('mainline-web.*/mainline-web') if path.is_socket()), None),
                'mapped Browser on its private display', session)
            assert all(path.stat().st_mode & 0o777 == 0o700 for path in (private_display, private_display.parent))
            assert not state()['windows'], 'The Browser created a window on the outer display'

            def video_state(since, dimensions, target, min_time=0):
                return next((row for row in reversed(server.views[since:])
                             if row.get('target', ['']) == [target] and int(row.get('ready', ['0'])[0]) >= 2
                             and row.get('vw') == ['320'] and row.get('vh') == ['180']
                             and row.get('paused') == ['false'] and not row.get('error')
                             and (int(row['width'][0]), int(row['height'][0])) == dimensions
                             and float(row['time'][0]) >= min_time), None)

            def pixel(label, x, y):
                with Image.open(frame(label)) as capture:
                    return capture.convert('RGB').getpixel((x, y))

            def colour(label, x, y, channel):
                rgb = pixel(label, x, y)
                if rgb[channel] > 225 and all(rgb[index] < 30 for index in range(3) if index != channel):
                    return rgb

            if idle_video:
                timeout = 8
                head = state()['outputs'][0]['name']

                def locked():
                    return subprocess.run([control, 'focus-output', head], env=env, timeout=3,
                                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0

                def requests():
                    wayland = trace.read_text(errors='replace')
                    active = re.findall(r'-> zwp_idle_inhibit_manager_v1[#@]\d+\.create_inhibitor\(', wayland)
                    dropped = re.findall(r'-> zwp_idle_inhibitor_v1[#@]\d+\.destroy\(', wayland)
                    return len(active), len(dropped)

                if idle_video == 'static':
                    assert not locked(), 'the paused browser page was already locked on entry'
                    wait_for(locked, 'regular timeout on the paused browser page', session, timeout=timeout+3)
                    assert requests() == (0, 0), requests()
                    frame('static-locked')
                    (result / 'idle-video-receipt.json').write_text(json.dumps({'case': idle_video, 'requests': requests()}))
                    return

                since = len(server.views)
                click(72, 172)
                inline = wait_for(lambda: video_state(since, (358, 510), '', .2), 'playing inline video', session)
                wait_for(lambda: colour('idle-inline-red', 168, 658, 0), 'red inline video pixels', session)
                dimensions, target, sample = (358, 510), '', (168, 658)
                if idle_video == 'fullscreen-pause':
                    click(72, 220)
                    dimensions, target, sample = (390, 630), 'div', (390, 630)
                    wait_for(lambda: video_state(since, dimensions, target), 'playing fullscreen video', session)

                start = time.monotonic()
                wait_for(lambda: requests()[0], 'Chromium video acquired the surface inhibitor', session)
                while time.monotonic() - start < 2 * timeout + .25:
                    assert not locked(), 'session locked during visible Chromium playback'
                    time.sleep(.25)
                elapsed = time.monotonic() - start
                last = video_state(since, dimensions, target, 2 * timeout)
                assert last and colour('idle-video-blue', *sample, 2), last
                acquired, released = requests()
                assert acquired == released + 1, (acquired, released)
                if idle_video == 'manual-lock':
                    started = time.monotonic()
                    stack.enter_context(process([lib / 'mainline-shell', '--wayland', '--lock'],
                                                env, result / 'manual-lock.log'))
                    wait_for(locked, 'explicit lock during Chromium playback', session, timeout=3)
                    frame('idle-video-locked')
                    receipt = {'case': idle_video, 'playing_without_input_s': elapsed,
                               'lock_after_request_s': time.monotonic() - started, 'requests': requests()}
                    (result / 'idle-video-receipt.json').write_text(json.dumps(receipt, indent=2) + '\n')
                    return

                if idle_video in ('pause', 'fullscreen-pause', 'parallel'):
                    if idle_video == 'fullscreen-pause':
                        resumed = len(server.views)
                        press(1)
                        wait_for(lambda: video_state(resumed, (358, 510), ''), 'inline video after Escape', session)
                        wait_for(lambda: colour('idle-video-restored', 168, 658, 2), 'restored inline video', session)
                    if idle_video == 'parallel':
                        click(72, 430)
                        wait_for(lambda: not colour('idle-first-video-hidden', *sample, 2),
                                 'first video hidden', session)
                        until = time.monotonic() + timeout + .25
                        while time.monotonic() < until:
                            assert not locked() and requests()[1] == released
                            time.sleep(.25)
                        assert float(server.views[-1]['secondTime'][0]) >= 2 * timeout
                        assert server.views[-1]['secondPaused'] == ['false']
                    paused = len(server.views)
                    click(72, 172)
                    pause_sample = wait_for(lambda: next((row for row in server.views[paused:]
                        if row.get('paused') == ['true'] and float(row['time'][0]) < duration - 1
                        and row['secondPaused'] == ['true']), None), 'browser media explicitly paused', session)
                elif idle_video == 'hidden':
                    click(72, 430)
                    assert video_state(since, dimensions, target, 2 * timeout)
                    wait_for(lambda: not colour('idle-video-hidden', *sample, 2), 'the active video was hidden', session)
                    assert server.views[-1]['paused'] == ['false']
                elif idle_video == 'close-tab':
                    click_control('Tabs: 1', height=48)
                    click_control('Close tab', last=True, height=48)
                elif idle_video == 'engine-crash':
                    engine = os.fsencode(web_session.engine_path())
                    profile = Path(env['XDG_DATA_HOME']) / 'mainline-shell/browser/chromium'
                    pid = int(os.readlink(profile / 'SingletonLock').rsplit('-', 1)[1])
                    pidfd = os.pidfd_open(pid)
                    try:
                        # Chromium can rewrite argv as one space-separated process title.
                        command = Path(f'/proc/{pid}/cmdline').read_bytes().replace(b'\0', b' ').split()
                        assert command[0] == engine and b'--remote-debugging-pipe' in command
                        assert b'--user-data-dir=' + os.fsencode(profile) in command
                        signal.pidfd_send_signal(pidfd, signal.SIGKILL)
                    finally:
                        os.close(pidfd)
                wait_for(lambda: requests()[1] > released, 'browser released the idle inhibitor', session,
                         timeout=timeout+3)
                start_release = time.monotonic()
                assert not locked(), 'browser inhibitor release did not start a fresh timeout'
                wait_for(locked, 'regular timer after Chromium video stopped or became hidden', session,
                         timeout=timeout+3)
                lock_after = time.monotonic() - start_release
                assert lock_after >= timeout - .5, lock_after
                frame('idle-video-locked')
                (result / 'idle-video-receipt.json').write_text(json.dumps({
                    'case': idle_video, 'idle_seconds': timeout, 'playing_without_input_s': elapsed,
                    'first_media_sample': inline, 'last_media_sample': last, 'requests': requests(),
                    'explicit_pause_sample': pause_sample if idle_video in ('pause', 'fullscreen-pause', 'parallel') else None,
                    'lock_after_release_s': lock_after}, indent=2) + '\n')
                return

            engine = web_session.engine_path()
            version = subprocess.run([engine, '--version'], capture_output=True, text=True, timeout=20).stdout.strip()
            results = {'engine_version': version}
            try:
                for target, button_y in (('div', 220), ('video', 268)):
                    since = len(server.views)
                    click(72, 172)
                    inline = wait_for(lambda: video_state(since, (358, 510), '', .2), 'playing inline video', session)
                    assert '/fixture.mp4' in server.requests
                    wait_for(lambda: colour(f'{target}-inline', 168, 658, 0), 'red inline video pixels', session)
                    started = time.monotonic()
                    click(72, button_y)
                    fullscreen = wait_for(lambda: video_state(since, (390, 630), target), 'fullscreen DOM target', session)
                    observed = float(fullscreen['time'][0])
                    try:
                        portrait = wait_for(lambda: video_state(since, (390, 630), target, observed+.2)
                                            and colour(f'{target}-portrait', 390, 630, 0),
                                            'decoded red fullscreen video', session, 2.5)
                    except RuntimeError:
                        latest = video_state(since, (390, 630), target)
                        if (target != 'video' or version != (2, 54, 3) or latest is None
                                or float(latest['time'][0]) - observed > .15):
                            frame(f'{target}-unexpected-black')
                            raise
                        results[target] = {'status': 'upstream-muted-fullscreen-suspension', 'before': fullscreen,
                                           'after': latest, 'latency_s': time.monotonic()-started}
                        frame(f'{target}-upstream-suspension')
                        resume_at = len(server.views)
                        press(1)
                        wait_for(lambda: video_state(resume_at, (358, 510), '', observed+.15),
                                 'inline playback resumes after Escape', session)
                        find('Browser menu')
                        continue
                    latency = time.monotonic() - started
                    rotate('90')
                    landscape = wait_for(lambda: video_state(since, (630, 390), target, 4.5),
                                         'rotated video progresses beyond four seconds', session, 10)
                    blue = wait_for(lambda: colour(f'{target}-landscape', 630, 390, 2),
                                    'decoded blue fullscreen video', session, 2.5)
                    press(1)
                    restored = wait_for(lambda: video_state(since, (598, 270), '', float(landscape['time'][0])+.2),
                                        'video progresses after fullscreen restoration', session)
                    find('Browser menu')
                    frame(f'{target}-restored')
                    results[target] = {'status': 'composed-video', 'inline': inline, 'portrait': portrait,
                                       'first_fullscreen_pixel_s': latency, 'landscape': landscape,
                                       'landscape_rgb': blue, 'restored': restored}
                    if target == 'div':
                        rotate('0')
                        initial = len(server.requests)
                        click_control('Browser menu', height=48)
                        click_control('Reload', height=48)
                        wait_for(lambda: '/' in server.requests[initial:], 'fresh video before bare fullscreen', session)
                        wait_for(lambda: web_frame('video-reloaded', (18, 102, 164), settled=True),
                                 'painted reloaded video document', session)
            finally:
                results['requests'] = server.requests
                results['observations'] = server.views
                (result / 'video-receipt.json').write_text(json.dumps(results, indent=2))
            print(json.dumps({key: results[key]['status'] for key in ('div', 'video')}))
            return

        def fullscreen_change(since, enabled, size):
            return next((row for row in server.views[since:] if row.get('page') == ['/']
                         and row['fullscreen'] == [str(enabled).lower()]
                         and tuple(int(row[key][0]) for key in ('width', 'height')) == size), None)

        def fullscreen_image(label):
            with Image.open(frame(label)) as image:
                pixels = image.convert('RGB')
                probes = ((2, 2), (2, pixels.height-3), (pixels.width-3, 2),
                          (pixels.width-3, pixels.height-3), (pixels.width//2, pixels.height//2))
                return all(pixels.getpixel(point) == (213, 25, 132) for point in probes)

        first = len(server.views)
        click(72, 172)  # Button calls the real DOM Fullscreen API.
        fullscreen = {}
        for angle, size in (('0', (390, 630)), ('90', (630, 390)), ('270', (630, 390))):
            if angle != '0':
                first = len(server.views) if angle == '90' else first
                rotate(angle)
            fullscreen[angle] = wait_for(lambda: fullscreen_change(first, True, size),
                                         f'fullscreen CSS viewport {angle}', session)
            exit_button = find('Exit full screen').get_extents(Atspi.CoordType.WINDOW)
            assert (exit_button.x, exit_button.y, exit_button.width, exit_button.height) == (16, 16, 48, 48)
            assert not controls('Browser menu')
            wait_for(lambda: fullscreen_image(f'05c-fullscreen-{angle}'), 'page paints full output', session)
        rotate('0')
        first = len(server.views)
        press(1)
        wait_for(lambda: fullscreen_change(first, False, (358, 510)), 'Escape restores Browser viewport', session)
        find('Browser menu')
        wait_for(lambda: web_frame('05d-fullscreen-escape', (18, 102, 164), settled=True),
                 'Escape restores the same visible document', session)

        for exit_route in ('page', 'button', 'edge'):
            first = len(server.views)
            click(72, 172)
            wait_for(lambda: fullscreen_change(first, True, (390, 630)), 're-enter fullscreen', session)
            first = len(server.views)
            if exit_route == 'page':
                wait_for(lambda: fullscreen_image('05e-fullscreen-before-page-exit'), 'ready fullscreen input', session)
                click(120, 96)
            elif exit_route == 'button':
                click_control('Exit full screen', height=48)
            else:
                pointer.send('move 3 300 390 630')
                pointer.send('press')
                for x in range(12, 72, 10):
                    pointer.send(f'move {x} 300 390 630')
                    time.sleep(.025)
                pointer.send('release')
            wait_for(lambda: fullscreen_change(first, False, (358, 510)), f'{exit_route} restores the viewport', session)
            find('Browser menu')
            wait_for(lambda: web_frame(f'05f-fullscreen-exit-{exit_route}', (18, 102, 164), settled=True),
                     'restore the same document', session)

        click(72, 124)  # real document link inside the viewport
        wait_for(lambda: '/article' in server.requests, 'article request', session)
        wait_for(lambda: web_frame('06-article', (50, 120, 68)), 'article WebKit pixels', session)
        click(72, 124)  # form field
        click_control('Browser menu', height=48)
        click_control('Keyboard', height=48)
        find('Enter')
        rotate('90')
        wait_for(lambda: probe('/article', 287), 'WebKit form moved beside the keyboard', session)
        wait_for(lambda: (key := find('q').get_extents(Atspi.CoordType.WINDOW)).x > 310 and key.y + key.height <= 390,
                 'WebKit form keyboard moved to landscape side', session)
        click_control('q')
        wait_for(lambda: probe('/article', value='q'), 'inline input sent to WebKit form after rotation', session)
        frame('07-web-form-ime')
        press(1)
        rotate('0')
        wait_for(lambda: web_frame('08-article-return', (50, 120, 68)), 'returned portrait article', session)
        click(72, 171)  # target=_blank on the actual article
        wait_for(lambda: '/reference' in server.requests, 'second live tab', session)
        wait_for(lambda: web_frame('09-reference', (166, 84, 50)), 'reference WebKit pixels', session)
        click_control('Tabs: 2', height=48)
        find('Fixture article')
        find('Fixture reference')
        frame('10-tabs')
        click_control('Fixture article')
        wait_for(lambda: web_frame('11-tab-history', (50, 120, 68)), 'restored article tab', session)
        previous = sum(row.get('page') == ['/'] for row in server.views)
        click_control('Back', height=48)
        # Chromium may restore the page from its back/forward cache without asking the server again:
        # the restored pixels are the proof, a new request is not required.
        wait_for(lambda: sum(row.get('page') == ['/'] for row in server.views) > previous
                 or web_frame('12-page-back', (18, 102, 164)), 'back restored the first document', session)
        wait_for(lambda: web_frame('12-page-back', (18, 102, 164)), 'back history in restored tab', session)
        click_control('Browser menu', height=48)
        find('Close')
        frame('12b-history-menu')
        click_control('Forward', height=48)
        wait_for(lambda: web_frame('13-page-forward', (50, 120, 68)), 'forward history in restored tab', session)
        click_control('Tabs: 2', height=48)
        click_control('Fixture reference')
        wait_for(lambda: web_frame('14-download-tab', (166, 84, 50)), 'download tab restored', session)
        click(75, 120)
        downloaded = downloads / 'Fixture.txt'
        wait_for(lambda: downloaded.exists() and downloaded.read_bytes() == PAYLOAD, 'real WebKit download', session)
        find('Open in Files')  # completed downloads automatically open the established Downloads page
        frame('15-completed-download')
        click_control('Fixture.txt', height=70)
        find('Show in Files')
        frame('15b-download-actions')
        rotate('90')
        wait_for(lambda: (node := control_rect('Open it')) and node.width > 220
                 and node.height == 48 and node.y + node.height <= 390, 'reflowed download actions', session)
        frame('15c-rotated-download-actions')
        click_control('Open it', height=48)
        find('Open as text')
        frame('15d-opened-downloaded-file')
        click_control('Back')
        find('Fixture.txt')
        click_control('Back')
        find('Open in Files')
        rotate('0')
        wait_for(lambda: (node := control_rect('Fixture.txt')) and node.width == 358
                 and node.height == 70, 'portrait download row restored', session)
        click_control('Fixture.txt', height=70)
        click_control('Show in Files', height=48)
        find('Fixture.txt')
        click_control('Back')
        find('Open in Files')
        assert downloaded.read_bytes() == PAYLOAD
        click_control('Back', height=48)
        click_control('Browser menu', height=48)
        find('Downloads')
        frame('16-menu')
        click_control('Downloads', height=48)
        find('Open in Files')
        frame('16b-downloads')
        click_control('Back')
        click_control('Tabs: 2', height=48)
        find('Fixture reference')
        click_control('Close tab', last=True, height=48)
        wait_for(lambda: not controls('Fixture reference'), 'selected tab closed', session)
        click_control('Done', height=48)
        resize(320, 520)
        compact = wait_for(lambda: probe('/article', 288), 'real compact CSS viewport', session)
        wait_for(lambda: web_frame('17-compact-page', (50, 120, 68)), 'compact painted article', session)
        click_control('Browser menu', height=48)
        find('Close')
        frame('17b-compact-menu-top')
        press(109)  # Page Down reveals actions that overflow the compact menu.
        find('Quit browser')
        frame('18-compact-menu-scroll')
        click_control('Browser settings', height=48)
        find('Browser settings', Atspi.Role.FRAME)
        find('Clear browsing data')
        frame('19-browser-settings')
        rotate('270')
        wait_for(lambda: (node := control_rect('Open downloads')) and node.width > 300
                 and node.y + node.height <= 320, 'reflowed browser settings', session)
        frame('20-browser-settings-rotated')
        click_control('Open downloads')
        find('Open in Files')
        click_control('Back', height=48)
        find('Clear browsing data')
        wait_for(lambda: (row := probe('/article')) and row.get('cookie') == ['ml_fixture=present'],
                 'test cookie persisted before clearing', session)
        # Every page so far came from the fixture: it is the one recorded site, without paths.
        recorded = json.loads(top_sites.read_text())['sites']
        assert [row['url'] for row in recorded] == [f'http://{site}/'] and recorded[0]['visits'] >= 2, recorded
        click_control('Clear browsing data')
        wait_for(lambda: 'Browsing data cleared' in (result / 'session.log').read_text(), 'WebKit clear acknowledgement', session)
        assert not top_sites.exists(), 'clearing browsing data erases the visit record'
        click_control('Back', height=48)
        wait_for(lambda: web_frame('21-settings-return', (50, 120, 68)), 'retained WebKit tab from settings', session)
        rotate('0')
        click_control('Browser menu', height=48)
        prior = len(server.views)
        requests = server.requests.count('/article')
        click_control('Reload', height=48)
        wait_for(lambda: server.requests.count('/article') > requests
                 and any(r.get('page') == ['/article'] and not r.get('cookie') for r in server.views[prior:]),
                 'actual cookie cleared on reloaded article', session)
        click_control('Browser menu', height=48)
        click_control('Downloads', height=48)
        click_control('Open in Files', height=48)
        click_control('Actions for Fixture.txt', height=48)
        click_control('Select', height=48)
        click_control('Trash', height=48)
        click_control('Hold to move to Trash', hold=2.2)
        wait_for(lambda: not downloaded.exists(), 'downloaded fixture moved to local trash', session)
        click_control('Back')
        find('Open in Files')
        assert not controls('Fixture.txt'), 'removed download must disappear from the live list'
        frame('22-download-trash-return')
        # The article was loaded again after the data was cleared: the start page offers that
        # one real site under its shortcuts, in the same grid, and opens it.
        click_control('Back', height=48)
        click_control('Start page', height=48)
        youtube = wait_for(lambda: control_rect('YouTube'), 'start page shortcuts', session)
        assert json.loads(top_sites.read_text())['sites'][0]['url'] == f'http://{site}/'
        press(109)  # Page Down: on this compact screen the block lies below the shortcuts' two rows.
        visited = wait_for(lambda: control_rect(site), 'most visited site on the start page', session)
        google = control_rect('Google')
        assert (visited.x, visited.width) == (youtube.x, youtube.width)
        assert google is None or visited.y > google.y + google.height
        time.sleep(.36)
        frame('23-most-visited')
        seen = len(server.requests)
        click_control(site)
        wait_for(lambda: '/' in server.requests[seen:], 'most visited site opened from the start page', session)
        print(json.dumps({'coverage': coverage, 'portrait_css': portrait, 'landscape_css': landscape, 'requests': server.requests,
                          'compact_css': compact, 'fullscreen_css': fullscreen, 'fullscreen_exit': ['Escape', 'page', 'button', 'edge'],
                          'download_bytes': len(PAYLOAD), 'xdg_download_open_trash': True,
                          'site_cookie_cleared': True, 'most_visited': {'site': site, 'visits_before_clear': recorded[0]['visits'],
                                                                         'absent_before_first_visit': True, 'cleared': True,
                                                                         'opened_from_start': True},
                          'cpu_requested': cpu}, indent=2))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stage', type=Path, required=True)
    parser.add_argument('--artifacts', type=Path, required=True)
    parser.add_argument('--cpu', action='store_true')
    scenario = parser.add_mutually_exclusive_group()
    scenario.add_argument('--video', action='store_true',
                          help='Verify decoded mobile video through the direct Wayland browser profile')
    scenario.add_argument('--idle-video', choices=('pause', 'fullscreen-pause', 'hidden', 'end', 'static', 'parallel',
                                                   'close-tab', 'engine-crash', 'manual-lock'),
                          help='Check video idle inhibition and release in the native Chromium profile')
    scenario.add_argument('--clipboard', action='store_true',
                          help='Verify ordinary Wayland text paste in browser forms')
    scenario.add_argument('--output-density', action='store_true',
                          help='Check native Chromium pixels and fullscreen glass across live scale changes')
    parser.add_argument('--direct-profile', action='store_true',
                        help='Exercise the direct profile in the test compositor')
    parser.add_argument('--allow-sandbox-fallback', action='store_true',
                        help='Record the explicit fallback on a runner that denies browser sandbox setup')
    options = parser.parse_args()
    options.artifacts.mkdir(parents=True, exist_ok=True)
    if (options.video or options.idle_video or options.clipboard) and options.allow_sandbox_fallback:
        parser.error('Video and clipboard tests require an operational Chromium sandbox')
    run_browser(options.stage.resolve(), options.artifacts.resolve(), options.cpu,
                options.allow_sandbox_fallback, options.video, options.clipboard, options.direct_profile,
                options.output_density, options.idle_video)


if __name__ == '__main__':
    main()
