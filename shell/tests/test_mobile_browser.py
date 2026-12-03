#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise a real WebKit page in the private native mobile compositor."""
import argparse
from contextlib import ExitStack
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import select
import subprocess
import tempfile
import threading
import time
from urllib.parse import parse_qs, urlsplit

import gi
from PIL import Image

gi.require_version('Atspi', '2.0')
from gi.repository import Atspi, GLib

from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


PAGES = {
    '/': ('Fixture start', '#1266a4', '<a href="/article">Continue</a>'
          '<section id="surface" style="background:#d51984"><button onclick="toggleFullscreen()">'
          'Toggle fullscreen</button></section>'),
    '/article': ('Fixture article', '#327844', '<input aria-label="Note">'
                 '<a href="/reference" target="_blank">Reference</a>'),
    '/reference': ('Fixture reference', '#a65432', '<a href="/file">Download file</a>'),
}
PAYLOAD = 'Документ WebKit\n'.encode()


class Site(BaseHTTPRequestHandler):
    def do_GET(self):
        url = urlsplit(self.path)
        self.server.requests.append(url.path)
        if url.path == '/metrics':
            self.server.views.append(parse_qs(url.query))
            self.send_response(204)
            self.end_headers()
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
        html = (f'<!doctype html><meta name="viewport" content="width=device-width, initial-scale=1">'
                f'<title>{title}</title><style>body{{margin:0;background:{color}}}'
                f'a,input,button{{box-sizing:border-box;display:block;width:60%;height:48px;color:#161616;background:#fff}}'
                f'#surface:fullscreen button{{position:absolute;left:100px;top:76px}}'
                f'</style>{body}<script>'
                'function toggleFullscreen(){if(document.fullscreenElement) document.exitFullscreen();'
                'else document.querySelector("#surface").requestFullscreen();}'
                'function report() {const note=document.querySelector("input");'
                'fetch("/metrics?"+new URLSearchParams({page:location.pathname,width:innerWidth,height:innerHeight,'
                'fullscreen:!!document.fullscreenElement,value:note?note.value:"",cookie:document.cookie}));}'
                'addEventListener("fullscreenchange", report);'
                'addEventListener("resize", report); addEventListener("input", report);'
                'addEventListener("pageshow", report); report();</script>')
        self.send_response(200)
        self.send_header('Content-type', 'text/html; charset=utf-8')
        self.send_header('Cache-Control', 'no-store')
        if self.server.requests.count('/') == 1 and url.path == '/':
            self.send_header('Set-Cookie', 'ml_fixture=present; Path=/')
        self.end_headers()
        self.wfile.write(html.encode())


def run_browser(stage, result, cpu, allow_sandbox_fallback=False):
    with tempfile.TemporaryDirectory(prefix='ml-browser.', dir='/tmp') as tmp, ExitStack() as stack:
        work = Path(tmp)
        server = stack.enter_context(ThreadingHTTPServer(('127.0.0.1', 0), Site))
        server.requests, server.views = [], []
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
                   DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={work}/absent-system', GTK_USE_PORTAL='0')
        if cpu:
            env['MAINLINE_SHELL_GPU'] = str(work / 'absent-gles')
        downloads = Path(env['HOME']) / 'Received over Browser'
        (Path(env['XDG_CONFIG_HOME']) / 'user-dirs.dirs').write_text('XDG_DOWNLOAD_DIR="$HOME/Received over Browser"\n')
        settings = Path(env['XDG_CONFIG_HOME']) / 'mainline-shell'
        settings.mkdir(mode=0o700)
        (settings / 'settings.json').write_text(json.dumps({'theme': 'daylight', 'effects': 2, 'language': 0}))
        session = stack.enter_context(process([stage / 'bin/mainline-shell-mobile', '--headless-test'], env,
                                              result / 'session.log'))
        runtime = Path(env['XDG_RUNTIME_DIR'])
        display = wait_for(lambda: next((path for path in runtime.glob('ml-mobile.*/wayland-*') if path.is_socket()), None),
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

        def click_control(name, *, last=False, height=None, hold=0):
            def ready():
                rect = control_rect(name, last)
                return rect if rect and (height is None or rect.height == height and rect.width >= height) else None
            target = name if height is None else f'{name} with a {height} lp target'
            rect = wait_for(ready, target, session)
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

        resize(390, 630)
        pointer = VirtualPointer(work, env)
        stack.callback(pointer.close)
        keyboard = stack.enter_context(subprocess.Popen([build_input(work)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == 'ready'
        click_control('Browser')
        find('Wikipedia')
        time.sleep(.36)
        frame('01-start')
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
        click_control('Enter', height=48)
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
        wait_for(lambda: sum(row.get('page') == ['/'] for row in server.views) > previous,
                 'back restored the first WebKit document', session)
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
        click_control('Clear browsing data')
        wait_for(lambda: 'Browsing data cleared' in (result / 'session.log').read_text(), 'WebKit clear acknowledgement', session)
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
        print(json.dumps({'coverage': coverage, 'portrait_css': portrait, 'landscape_css': landscape, 'requests': server.requests,
                          'compact_css': compact, 'fullscreen_css': fullscreen, 'fullscreen_exit': ['Escape', 'page', 'button', 'edge'],
                          'download_bytes': len(PAYLOAD), 'xdg_download_open_trash': True,
                          'site_cookie_cleared': True, 'cpu_requested': cpu}, indent=2))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stage', type=Path, required=True)
    parser.add_argument('--artifacts', type=Path, required=True)
    parser.add_argument('--cpu', action='store_true')
    parser.add_argument('--allow-sandbox-fallback', action='store_true',
                        help='Record the explicit fallback on a runner that denies browser sandbox setup')
    options = parser.parse_args()
    options.artifacts.mkdir(parents=True, exist_ok=True)
    run_browser(options.stage.resolve(), options.artifacts.resolve(), options.cpu, options.allow_sandbox_fallback)


if __name__ == '__main__':
    main()
