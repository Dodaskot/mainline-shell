#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check the first presented frames while a real mobile renderer is delayed."""
import argparse
from contextlib import closing, contextmanager, ExitStack
import json
import os
from pathlib import Path
import re
import select
import signal
import subprocess
import time

from PIL import Image, ImageChops, ImageStat
from private_bus import start_private_test
from test_mobile_cold_start import private_session, rotation_dark_tiles, screencopy_ready_ns, traced_renderer_libdir
from test_session_lock import process
from test_sway_session import VirtualPointer, wait_for

PORTRAIT = (540, 1204)
LANDSCAPE = PORTRAIT[::-1]
MATTE = (43, 51, 66)
OUTPUT_COMMIT = re.compile(
    r'rotation output output=HEADLESS-1 commit=(\d+) at=(\d+)\.(\d+) transform=(\d+) cover=(\w+)')
PRESENT = re.compile(r'rotation present output=HEADLESS-1 commit=(\d+) at=(\d+)\.(\d+)')
LAYER_READY = re.compile(r'rotation layer output=HEADLESS-1 seq=(\d+) configure=(\d+) '
                         r'surface=(\d+)x(\d+) buffer=(\d+)x(\d+) ready=1 at=(\d+)\.(\d+)')
CLIENT_PRESENT = re.compile(r'shell-profile presented frame=(\d+) .*present_ns=(\d+)')


@contextmanager
def delay_renderer(pid, session):
    os.kill(pid, signal.SIGSTOP)
    try:
        wait_for(lambda: Path(f'/proc/{pid}/status').read_text().split('State:\t',1)[1].startswith('T'),
                 'private renderer stopped',session)
        yield
    finally:
        os.kill(pid, signal.SIGCONT)


def image_error(frame, expected):
    size = (96, 96)
    a = frame.convert('RGB').resize(size, Image.Resampling.BILINEAR)
    b = expected.convert('RGB').resize(size, Image.Resampling.BILINEAR)
    return max(ImageStat.Stat(ImageChops.difference(a,b)).mean)


def exercise(stage, out, scale, lock_during_preview=False, touch_compositor=None):
    import gi
    gi.require_version('Atspi', '2.0')
    from gi.repository import Atspi, GLib

    out.mkdir(parents=True, exist_ok=True)
    log = out/'session.log'
    runtime = Path(os.environ['XDG_RUNTIME_DIR'])
    home = runtime/'home'
    home.mkdir()
    renderer_trace = out/'renderer-wayland.log'
    lib = traced_renderer_libdir(stage/'lib/mainline-shell', runtime, renderer_trace)
    settings = Path(os.environ['XDG_CONFIG_HOME'])/'mainline-shell'
    settings.mkdir(parents=True)
    (settings/'settings.json').write_text('{"theme":"daylight","language":0,"effects":1}')
    (home/'Documents').mkdir()
    # The launcher accepts an integer fallback; output management sets the actual DPI below.
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_MOBILE_SCALE=str(round(scale)),
               MAINLINE_SHELL_GPU='0', MAINLINE_SHELL_PROFILE='1', MAINLINE_TEST_ROTATION_TRACE='1',
               WLR_RENDERER='pixman', XDG_DATA_DIRS=str(stage/'share')+':/usr/local/share:/usr/share',
               DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={runtime}/absent-system')
    if lock_during_preview:
        env['WAYLAND_DEBUG'] = 'server'
    if touch_compositor:
        compositor = lib/'mainline-compositor'
        compositor.unlink()
        compositor.symlink_to(touch_compositor)
        touch_fifo = runtime/'rotation-touch'
        os.mkfifo(touch_fifo,0o600)
        env['MAINLINE_TEST_ROTATION_TOUCH_FIFO'] = str(touch_fifo)
    receipt = {'scale': scale, 'captures': {}, 'pass': False}

    def raster_size(logical):
        return tuple(round(extent * scale) for extent in logical)

    def save():
        (out/'receipt.json').write_text(json.dumps(receipt,indent=2)+'\n')

    with private_session([stage/'bin/mainline-shell-mobile','--headless-test'],env,log) as session:
        display = wait_for(lambda: next((s for s in runtime.glob('ml-mobile.*/wayland-*') if s.is_socket()),None),
                           'private mobile display', session)
        env.update(XDG_RUNTIME_DIR=str(display.parent),WAYLAND_DISPLAY=display.name)
        def command(*args):
            return subprocess.check_output(args,env=env,timeout=5,text=True)

        def rotate(transform):
            command('wlr-randr','--output','HEADLESS-1','--transform',transform)

        def capture(tag, logical, cover=None, transform=None):
            path = out/f'{tag}.png'
            start = time.monotonic_ns()
            trace = subprocess.run(['grim','-l','0','-o','HEADLESS-1',path],env=dict(env,WAYLAND_DEBUG='client'),
                                   capture_output=True,text=True,check=True,timeout=4).stderr
            copied = screencopy_ready_ns(trace)
            output_trace = log.read_text()
            matches = [(int(seq),int(tx),kind) for seq,sec,ns,tx,kind in OUTPUT_COMMIT.findall(output_trace)
                       if int(sec)*10**9+int(ns)==copied]
            assert matches, (tag,start,copied)
            seq, tx, kind = matches[-1]
            present = next((int(s)*10**9+int(ns) for n,s,ns in PRESENT.findall(output_trace) if int(n)==seq),None)
            with Image.open(path) as frame:
                image = frame.convert('RGB')
            receipt['captures'][tag] = dict(begin_ns=start, copied_ns=copied, present_ns=present, end_ns=time.monotonic_ns(),
                                            commit=seq, transform=tx, cover=kind, size=image.size)
            save()
            assert image.size == raster_size(logical), (tag,image.size,logical)
            assert cover is None or cover == kind, (tag,kind)
            assert transform is None or transform == tx, (tag,tx)
            assert present is not None, (tag, seq, 'no present receipt')
            return image

        def visible(tag, logical, labels):
            def read():
                image = capture(tag,logical)
                if receipt['captures'][tag]['cover'] != 'none':
                    return None
                if max(map(max,rotation_dark_tiles(image.convert('L')))) > 15:
                    return None
                image.crop((0,0,image.width,image.height*3//4)).save(out/'ocr.png')
                words = subprocess.check_output(['tesseract',out/'ocr.png','stdout','--psm','11'],
                                                stderr=subprocess.DEVNULL,text=True,timeout=4)
                # Sparse OCR can merge neighboring words at 100%. Keep every
                # expected letter and require the phrase on a single line.
                lines = [''.join(line.casefold().split()) for line in words.splitlines()]
                labels_visible = all(any(''.join(label.casefold().split()) in line for line in lines)
                                     for label in labels)
                return image if labels_visible else None
            return wait_for(read,f'visible {tag}',session)

        def preview(tag, old, size, tx):
            frame = capture(tag,size,'preview',tx)
            fit = min(frame.width/old.width,frame.height/old.height)
            width,height = int(old.width*fit),int(old.height*fit)
            left,top = (frame.width-width)//2,(frame.height-height)//2
            error = image_error(frame.crop((left,top,left+width,top+height)),old)
            assert error < 12, (tag,'preview does not match the upright old frame',error)
            assert all(max(abs(a-b) for a,b in zip(frame.getpixel(p),MATTE))<=2
                       for p in ((10,10),(frame.width-11,frame.height-11))), (tag,'matte does not fill the display')
            receipt['captures'][tag]['upright_error'] = round(error,2)
            save()

        def tap(pointer, x, y, size, wait_for_enter=False):
            trace_start = renderer_trace.stat().st_size
            pointer.send(f'move {x} {y} {size[0]} {size[1]}')
            if wait_for_enter:
                # The pointer injector may acknowledge motion before the
                # renderer acquires its new seat pointer and receives enter.
                wait_for(lambda: re.search(r'wl_pointer[#@]\d+\.enter\(',
                                           renderer_trace.read_bytes()[trace_start:].decode(errors='replace')),
                         'pointer enters the mobile surface', session)
            pointer.send('press')
            pointer.send('release')

        def find_control(name, *, dock=False):
            try:
                while GLib.MainContext.default().iteration(False):
                    pass
                for app_index in range(desktop.get_child_count()):
                    app = desktop.get_child_at_index(app_index)
                    if not app or app.get_process_id() != pid:
                        continue
                    for frame_index in range(app.get_child_count()):
                        frame = app.get_child_at_index(frame_index)
                        frame.clear_cache()
                        for item_index in range(frame.get_child_count()):
                            item = frame.get_child_at_index(item_index)
                            if item.get_name() != name:
                                continue
                            box = item.get_extents(Atspi.CoordType.WINDOW)
                            state = item.get_state_set()
                            if (box.width > 0 and box.height > 0
                                    and 0 <= box.x < box.x + box.width <= PORTRAIT[0]
                                    and (PORTRAIT[1] // 2 if dock else 0) <= box.y < box.y + box.height <= PORTRAIT[1]
                                    and state.contains(Atspi.StateType.SHOWING)
                                    and state.contains(Atspi.StateType.ENABLED)):
                                return box.x + box.width // 2, box.y + box.height // 2
            except (AttributeError, GLib.Error):
                return None
            return None

        def tap_control(pointer, name, *, dock=False, wait_for_enter=False):
            point = wait_for(lambda: find_control(name, dock=dock), f'visible {name} control', session)
            tap(pointer, *point, PORTRAIT, wait_for_enter=wait_for_enter)

        def verify_frozen_frames(first, last):
            captures = receipt['captures']
            lo,hi = captures[first]['commit'],captures[last]['commit']
            frames = [(int(seq),kind) for seq,_,_,_,kind in OUTPUT_COMMIT.findall(log.read_text())
                      if lo<=int(seq)<=hi]
            assert frames and all(kind in ('preview','fallback') for _,kind in frames), frames
            receipt.setdefault('frozen_frames',{})[first] = frames

        def verify_handoff(preview_tag, settled_tag, logical, labels):
            captures = receipt['captures']
            lower = captures[preview_tag]['copied_ns']
            transform = captures[settled_tag]['transform']
            buffer_size = raster_size(logical)

            def matching_present():
                profile = log.read_text()
                presents = {int(seq): int(sec)*10**9+int(ns) for seq,sec,ns in PRESENT.findall(profile)}
                client = {int(ns): int(frame) for frame,ns in CLIENT_PRESENT.findall(renderer_trace.read_text())}
                ready = None
                for layer in LAYER_READY.findall(profile):
                    seq, configure, w, h, bw, bh, sec, ns = map(int, layer)
                    when = sec*10**9+ns
                    if (w,h)==logical and (bw,bh)==buffer_size and when>lower:
                        ready = seq,configure,when
                        break
                if ready is None:
                    return None
                seq, configure, when = ready
                for n,sec,ns,tx,cover in OUTPUT_COMMIT.findall(profile):
                    committed = int(sec)*10**9+int(ns)
                    n,tx = int(n),int(tx)
                    at = presents.get(n)
                    if tx==transform and committed>=when and at in client:
                        assert cover=='none', (settled_tag,n,cover)
                        return dict(layer_seq=seq,configure=configure,layer_commit_ns=when,
                                    output_seq=n,client_frame=client[at],present_ns=at,
                                    logical_size=logical,buffer_size=buffer_size)
                return None

            matched = wait_for(matching_present,'matching renderer and output presentation',session)
            after = settled_tag+'-after-present'
            visible(after,logical,labels)
            captured = captures[after]
            assert captured['begin_ns']>=matched['present_ns'], (after,matched,captured)
            assert captured['transform']==transform, captured
            later = [(int(seq),kind) for seq,_,_,tx,kind in OUTPUT_COMMIT.findall(log.read_text())
                     if int(tx)==transform and matched['output_seq']<=int(seq)<=captured['commit']]
            assert later and all(kind=='none' for _,kind in later), later
            receipt.setdefault('handoffs',{})[settled_tag] = dict(matched, capture=after, output_frames=later)
            save()

        def verify_touch_transitions(old, pid, labels):
            def touch(command):
                with os.fdopen(os.open(touch_fifo, os.O_WRONLY | os.O_NONBLOCK), 'wb') as stream:
                    stream.write(command.encode())

            def events(offset):
                suffix = renderer_trace.read_bytes()[offset:].decode(errors='replace')
                return re.findall(r'wl_touch[#@]\d+\.(down|motion|up|cancel)\(', suffix)

            receipt['touch_transitions'] = []
            for name, transform, logical in (('90',1,LANDSCAPE),('normal',0,PORTRAIT),
                                              ('270',3,LANDSCAPE),('normal',0,PORTRAIT)):
                step = len(receipt['touch_transitions'])
                preview_tag = f'touch-{step}-{name}-preview'
                settled_tag = f'touch-{step}-{name}-settled'
                trace_start = renderer_trace.stat().st_size
                touch('down 0.48 0.48\n')
                wait_for(lambda: events(trace_start)==['down'], 'existing Shell touch contact', session)
                with delay_renderer(pid, session):
                    rotate(name)
                    preview(preview_tag,old,logical,transform)
                    sent = log.stat().st_size
                    touch('motion 0.51 0.51\nup\n')
                    wait_for(lambda: b'rotation touch fixture up\n' in log.read_bytes()[sent:],
                             'original contact moved and lifted before renderer resume', session)
                old = visible(settled_tag,logical,labels)
                verify_handoff(preview_tag,settled_tag,logical,labels)
                observed = events(trace_start)
                assert observed == ['down','cancel'], observed
                receipt['touch_transitions'].append({'transform': name, 'preview': preview_tag,
                                                      'settled': settled_tag, 'events': observed})
                save()

            trace_start = renderer_trace.stat().st_size
            x, y = wait_for(lambda: find_control('Home', dock=True), 'visible Home dock control', session)
            touch(f'down {x / PORTRAIT[0]:.10f} {y / PORTRAIT[1]:.10f}\nup\n')
            visible('home-after-touch-rotation',PORTRAIT,('Favorites','Files'))
            assert events(trace_start) == ['down','up'], events(trace_start)
            receipt['touch_input_restored'] = True

        def verify_lock_transition(old, pid):
            binary = stage/'lib/mainline-shell/mainline-shell'

            def painted_lock(tag):
                capture(tag,LANDSCAPE,'none',1)
                words = subprocess.check_output(['tesseract',out/f'{tag}.png','stdout','--psm','11'],
                                                stderr=subprocess.DEVNULL,text=True,timeout=4).casefold()
                assert 'search in folder' not in words, (tag,words)
                return 'swipe up to unlock' in words

            with ExitStack() as stack:
                with delay_renderer(pid, session):
                    trace_start = renderer_trace.stat().st_size
                    rotate('90')
                    preview('before-lock-preview',old,LANDSCAPE,1)
                    before = receipt['captures']['before-lock-preview']['commit']
                    read, write = os.pipe()
                    try:
                        lock_env = dict(env, MAINLINE_LOCK_READY_FD=str(write), WAYLAND_DEBUG='client')
                        locker = stack.enter_context(process([binary,'--wayland','--lock'], lock_env,
                                                             out/'lock-wayland.log', pass_fds=(write,)))
                        assert select.select([read], [], [], 5)[0] and os.read(read, 1) == b'L', 'lock acknowledgement missing'
                    finally:
                        os.close(read)
                        os.close(write)
                    wait_for(lambda: painted_lock('locked-90'), 'lock cover replaced the stalled preview', locker)
                    # The normal output-management client cannot reconfigure a locked session.
                    denied = subprocess.run(['wlr-randr','--output','HEADLESS-1','--transform','270'],
                                            env=dict(env,WAYLAND_DEBUG='client'),capture_output=True,text=True,timeout=5)
                    (out/'locked-output-request.log').write_text(denied.stderr)
                    assert denied.returncode != 0 and re.search(r'zwlr_output_configuration_v1[#@]\d+\.failed\(\)', denied.stderr)
                # The resumed Shell can commit its new layout under the lock.
                width, height = raster_size(LANDSCAPE)
                buffer_commit = re.compile(
                    rf'create_buffer\(new id (wl_buffer[#@]\d+), 0, {width}, {height}, [^\n]+\).*?'
                    r'(wl_surface[#@]\d+)\.attach\(\1, [^\n]+\).*?\2\.commit\(\)', re.DOTALL)
                wait_for(lambda: buffer_commit.search(renderer_trace.read_bytes()[trace_start:].decode(errors='replace')),
                         'resumed Shell committed under the lock', session)
                wait_for(lambda: painted_lock('locked-after-resume'), 'lock cover after renderer resume', locker)

            trace = log.read_text()
            request = re.search(r'ext_session_lock_manager_v1#\d+\.lock\(new id (ext_session_lock_v1#\d+)\)', trace)
            assert request, 'missing compositor lock request'
            confirmed = re.search(r'-> '+re.escape(request[1])+r'\.locked\(\)', trace)
            assert confirmed and request.end() < confirmed.start(), 'missing compositor lock acknowledgement'
            last = receipt['captures']['locked-after-resume']['commit']
            pending, locked = [], []
            for commit in OUTPUT_COMMIT.finditer(trace):
                seq, kind = int(commit[1]), commit[5]
                if before <= seq <= last:
                    frames = pending if commit.start() < request.start() else locked
                    frames.append((seq,kind))
            receipt['lock_transition'] = {'acknowledged': True, 'preview_commit': before,
                                          'first_locked_capture': receipt['captures']['locked-90']['commit'],
                                          'pre_request_frames': pending, 'locked_frames': locked,
                                          'locked_output_change_denied': True, 'resumed_commit_under_lock': True}
            save()
            # The preview timer can expire while the locker is still starting.
            # Once the compositor receives the lock request, neither cover may be presented.
            pending_covers = [kind for _,kind in pending]
            cover_order = ('preview', 'fallback')
            assert pending_covers and pending_covers[0] == 'preview', pending
            assert all(kind in cover_order for kind in pending_covers), pending
            assert pending_covers == sorted(pending_covers, key=cover_order.index), pending
            assert locked and locked[-1][0] == last and all(kind == 'none' for _,kind in locked), locked
            first_present = next((frame for frame in PRESENT.finditer(trace) if int(frame[1]) == locked[0][0]), None)
            assert first_present and request.end() < first_present.start() < confirmed.start(), locked

        desktop = None
        try:
            w,h = raster_size(PORTRAIT)
            command('wlr-randr','--output','HEADLESS-1','--custom-mode',f'{w}x{h}@60Hz','--scale',str(scale))
            pid_path = display.parent/'mainline-shell/shell.pid'
            pid = int(wait_for(lambda: pid_path.read_text() if pid_path.exists() else None,'renderer pid',session))
            process_env = dict(field.split(b'=', 1) for field in
                               Path(f'/proc/{pid}/environ').read_bytes().split(b'\0') if b'=' in field)
            os.environ['DBUS_SESSION_BUS_ADDRESS'] = os.fsdecode(process_env[b'DBUS_SESSION_BUS_ADDRESS'])
            os.environ.pop('AT_SPI_BUS_ADDRESS', None)
            Atspi.init()
            desktop = Atspi.get_desktop(0)
            visible('home',PORTRAIT,('Favorites','Files'))
            with closing(VirtualPointer(runtime,env)) as pointer:
                tap_control(pointer,'Files',wait_for_enter=True)
                files = ('Files','Home folder','Search in folder')
                old = visible('portrait',PORTRAIT,files)
                with delay_renderer(pid, session):
                    rotate('90')
                    for i in range(3):
                        preview(f'90-preview-{i}',old,LANDSCAPE,1)
                    rotate('270')
                    preview('270-before-ack',old,LANDSCAPE,3)
                    verify_frozen_frames('90-preview-0','270-before-ack')
                landscape = visible('270-settled',LANDSCAPE,files)
                verify_handoff('270-before-ack','270-settled',LANDSCAPE,files)
                rotate('90')
                rotated = capture('90-from-270',LANDSCAPE,'none',1)
                assert image_error(rotated,landscape) < 12, 'same-size rotation changed orientation'
                with delay_renderer(pid, session):
                    rotate('normal')
                    for i in range(3):
                        preview(f'portrait-preview-{i}',landscape,PORTRAIT,0)
                    # The old page must disappear at the deadline. The
                    # navigation surface may remain above the fallback.
                    time.sleep(2.1)
                    fallback = capture('unresponsive-fallback',PORTRAIT,'fallback',0)
                    page = fallback.crop((0,0,fallback.width,fallback.height-round(72*scale)))
                    assert ImageStat.Stat(page).stddev == [0,0,0], 'stale page visible after expiry'
                    assert max(abs(a-b) for a,b in zip(fallback.getpixel((10,10)),MATTE))<=2
                    command('wlr-randr','--json')
                    verify_frozen_frames('portrait-preview-0','unresponsive-fallback')
                portrait = visible('portrait-restored',PORTRAIT,files)
                verify_handoff('unresponsive-fallback','portrait-restored',PORTRAIT,files)
                with delay_renderer(pid, session):
                    rotate('90')
                    preview('90-before-ack',portrait,LANDSCAPE,1)
                visible('90-settled',LANDSCAPE,files)
                verify_handoff('90-before-ack','90-settled',LANDSCAPE,files)
                rotate('normal')
                visible('portrait-final',PORTRAIT,files)
                verify_handoff('90-settled-after-present','portrait-final',PORTRAIT,files)
                if touch_compositor:
                    verify_touch_transitions(visible('files-before-active-touch',PORTRAIT,files), pid, files)
                else:
                    tap_control(pointer,'Home',dock=True)
                    visible('home-after-rotation',PORTRAIT,('Favorites','Files'))
                if lock_during_preview:
                    tap_control(pointer,'Files')
                    verify_lock_transition(visible('files-before-lock',PORTRAIT,files), pid)
            receipt['pass'] = True
        finally:
            save()
            if desktop is not None:
                Atspi.exit()


if __name__ == '__main__':
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stage',type=Path,required=True)
    parser.add_argument('--artifacts',type=Path,required=True)
    parser.add_argument('--scale',type=float,required=True,choices=(1,1.25,1.5,2))
    parser.add_argument('--lock-during-preview',action='store_true',help='also lock a stalled native mobile session')
    parser.add_argument('--touch-compositor',type=Path,
                        help='also test active touches with the .protocols/mobile-rotation-touch test compositor')
    args = parser.parse_args()
    exercise(args.stage.resolve(),args.artifacts.resolve(),args.scale,args.lock_during_preview,
             args.touch_compositor.resolve() if args.touch_compositor else None)
    print(f'PASS mobile rotation preview and recovery at {args.scale*100:g}%')
