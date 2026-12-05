#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check the first presented frames while a real mobile renderer is delayed."""
import argparse
from contextlib import closing, contextmanager
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import time

from PIL import Image, ImageChops, ImageStat
from private_bus import start_private_test
from test_mobile_cold_start import private_session, rotation_dark_tiles, traced_renderer_libdir
from test_sway_session import VirtualPointer, wait_for

PORTRAIT = (540, 1204)
LANDSCAPE = PORTRAIT[::-1]
MATTE = (43, 51, 66)
COPY_READY = re.compile(r'zwlr_screencopy_frame_v1#\d+\.ready\((\d+), (\d+), (\d+)\)')
OUTPUT_COMMIT = re.compile(
    r'rotation output output=HEADLESS-1 commit=(\d+) at=(\d+)\.(\d+) transform=(\d+) cover=(\w+)')
PRESENT = re.compile(r'rotation present output=HEADLESS-1 commit=(\d+) at=(\d+)\.(\d+)')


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


def exercise(stage, out, scale):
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
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_MOBILE_SCALE=str(scale),
               MAINLINE_SHELL_GPU='0', MAINLINE_SHELL_PROFILE='1', MAINLINE_TEST_ROTATION_TRACE='1',
               WLR_RENDERER='pixman', XDG_DATA_DIRS=str(stage/'share')+':/usr/local/share:/usr/share',
               DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={runtime}/absent-system')
    receipt = {'scale': scale, 'captures': {}, 'pass': False}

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
            ready = COPY_READY.search(trace)
            assert ready, (tag,'missing screencopy timestamp',trace)
            hi,lo,nsec = map(int,ready.groups())
            copied = ((hi<<32)|lo)*10**9+nsec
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
            assert image.size == tuple(n*scale for n in logical), (tag,image.size,logical)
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
                return image if all(label.casefold() in words.casefold() for label in labels) else None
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

        def tap(pointer, x, y, size):
            pointer.send(f'move {x} {y} {size[0]} {size[1]}')
            pointer.send('press')
            pointer.send('release')

        def verify_frozen_frames(first, last):
            captures = receipt['captures']
            lo,hi = captures[first]['commit'],captures[last]['commit']
            frames = [(int(seq),kind) for seq,_,_,_,kind in OUTPUT_COMMIT.findall(log.read_text())
                      if lo<=int(seq)<=hi]
            assert frames and all(kind in ('preview','fallback') for _,kind in frames), frames
            receipt.setdefault('frozen_frames',{})[first] = frames

        try:
            w,h = PORTRAIT
            command('wlr-randr','--output','HEADLESS-1','--custom-mode',f'{w*scale}x{h*scale}@60Hz','--scale',str(scale))
            pid_path = display.parent/'mainline-shell/shell.pid'
            pid = int(wait_for(lambda: pid_path.read_text() if pid_path.exists() else None,'renderer pid',session))
            visible('home',PORTRAIT,('Favorites','Files'))
            with closing(VirtualPointer(runtime,env)) as pointer:
                tap(pointer,95,450,PORTRAIT)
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
                rotate('90')
                rotated = capture('90-from-270',LANDSCAPE,'none',1)
                assert image_error(rotated,landscape) < 12, 'same-size rotation changed orientation'
                with delay_renderer(pid, session):
                    rotate('normal')
                    for i in range(3):
                        preview(f'portrait-preview-{i}',landscape,PORTRAIT,0)
                    # The old image must disappear at the deadline, even
                    # though the control socket and output are still usable.
                    time.sleep(2.1)
                    fallback = capture('unresponsive-fallback',PORTRAIT,'fallback',0)
                    assert ImageStat.Stat(fallback).stddev == [0,0,0], 'stale client visible after expiry'
                    assert max(abs(a-b) for a,b in zip(fallback.getpixel((10,10)),MATTE))<=2
                    command('wlr-randr','--json')
                    verify_frozen_frames('portrait-preview-0','unresponsive-fallback')
                visible('portrait-restored',PORTRAIT,files)
                tap(pointer,66,1150,PORTRAIT)
                visible('home-after-rotation',PORTRAIT,('Favorites','Files'))
            receipt['pass'] = True
        finally:
            save()


if __name__ == '__main__':
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stage',type=Path,required=True)
    parser.add_argument('--artifacts',type=Path,required=True)
    parser.add_argument('--scale',type=int,required=True,choices=(1,2))
    args = parser.parse_args()
    exercise(args.stage.resolve(),args.artifacts.resolve(),args.scale)
    print(f'PASS mobile rotation preview and recovery at {args.scale*100}%')
