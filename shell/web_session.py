#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Chromium page engine of the Mainline Shell browser, ported from the Recovery's web_session.py.

The renderer starts web_launch.py with three descriptors: fd 0 is its control socket
(SOCK_SEQPACKET), fd 5 holds two frame slots, fd 6 is the renderer's own frame socket. The
off-screen compositor (mainline-web-compositor, the Recovery's ui/web_compositor.c) copies
Chromium's window into a slot and tells the renderer F<slot>:<w>x<h>:<generation> on fd 6; the
renderer gives a slot back with A<slot> there. Everything else (addresses, tabs, input, title,
history, downloads) travels as one-letter messages on fd 0, the protocol of browser.py (WebKitGTK)
that this replaces, and Chromium is driven over its DevTools pipe (fds 3 and 4).

Mainline changes against the Recovery's session (2026-12-05):
- the page has the size the renderer asks for (v<generation> <w> <h> <pw> <ph>): w x h CSS pixels
  drawn at pw x ph device pixels, so the renderer copies it 1:1 on any output scale;
- the PC keeps Chromium's site isolation and its own user agent; the phone keeps the Recovery's
  Android user agent and its choices;
- the sandbox stays on; it is off only in the Android preview's PRoot guest, after the kernel says
  so (sandbox_impossible, from browser_policy.py), and that is written to the log;
- the profile is ~/.local/share/mainline-shell/browser (0700): Chromium keeps its own cookies there,
  so the Recovery's sign-in export is not needed; the start page's most visited sites are counted
  here (browser_history.py) from finished loads;
- downloads go through browser_downloads.py into XDG Downloads.
"""
from __future__ import annotations

from collections import deque
import ctypes
import fcntl
import json
import os
from pathlib import Path
import re
import select
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
from urllib.parse import quote_plus, urlsplit

# The page's own world: its bindings and marks are invisible to the page's scripts (Recovery, 2026-11-21).
WORLD = 'mainline'
# Tabs stay live while there is memory for them (Recovery, 2026-11-29): the least recently used leaves first.
LIVE_TABS = 12
TAB_TARGETS = 4
LIVE_FREE_MIB = 700
LIVE_CHECK_EVERY = 2.0
PENDING_COMMANDS = 32
CLIPBOARD_LIMIT = 65536
MAX_VIEWPORT_EDGE = 4096
MAX_PIXEL_EDGE = 8192
# "Desktop site" on the phone, as Chrome on Android asks for it: a 980 CSS pixel wide layout.
DESKTOP_WIDTH = 980
FULLSCREEN_WATCH = (
    "(()=>{if(window.__mainlineFull)return;window.__mainlineFull=1;const tell=()=>{const e=document.fullscreenElement||"
    "document.webkitFullscreenElement;let w=0,h=0;if(e){const v=e.tagName==='VIDEO'?e:e.querySelector('video');"
    "if(v&&v.videoWidth){w=v.videoWidth;h=v.videoHeight}else{const r=e.getBoundingClientRect();w=r.width;h=r.height}}"
    "try{mainlineFullscreen(JSON.stringify({on:!!e,w:w,h:h}))}catch(x){}};"
    "document.addEventListener('fullscreenchange',tell,true);document.addEventListener('webkitfullscreenchange',tell,true)})()")
# The phone's memory (Recovery, 2026-11-22): a video of more pixels than 1080p is said to be unsupported.
MEDIA_CAP = (
    "(()=>{if(window.__mainlineMedia)return;window.__mainlineMedia=1;const most=1920*1088;"
    "const big=t=>{const w=/width=(\\d+)/.exec(t||''),h=/height=(\\d+)/.exec(t||'');"
    "return !!(w&&h&&(+w[1])*(+h[1])>most)};"
    "for(const n of ['MediaSource','ManagedMediaSource','WebKitMediaSource']){const M=window[n];"
    "if(M&&typeof M.isTypeSupported==='function'){const f=M.isTypeSupported.bind(M);"
    "M.isTypeSupported=t=>big(t)?false:f(t)}}"
    "const c=navigator.mediaCapabilities;if(c&&c.decodingInfo){const d=c.decodingInfo.bind(c);"
    "c.decodingInfo=q=>{const v=q&&q.video;if(v&&v.width*v.height>most)"
    "return Promise.resolve({supported:false,smooth:false,powerEfficient:false});return d(q)}}})()")
# What a page plays, for the media card (Recovery, 2026-11-22): told on media events only, never asked.
MEDIA_WATCH = (
    "(()=>{if(window.__mainlineMediaWatch)return;window.__mainlineMediaWatch=1;let last=null,cur=null,held=[];"
    "const all=()=>[...document.querySelectorAll('video,audio')];"
    "const seen=e=>{if(e.tagName==='AUDIO')return 1;const r=e.getBoundingClientRect();"
    "const w=Math.min(r.right,innerWidth)-Math.max(r.left,0),h=Math.min(r.bottom,innerHeight)-Math.max(r.top,0);return w>0&&h>0?w*h:0};"
    "const pick=()=>{const on=all().filter(e=>!e.paused&&!e.ended);if(on.length){on.sort((a,b)=>(b.muted?0:1)-(a.muted?0:1)||seen(b)-seen(a));return cur=on[0]}"
    "return cur&&cur.isConnected?cur:null};"
    "const tell=()=>{const m=pick();let s='';"
    "if(m&&(m.currentTime>0||!m.paused)){const md=navigator.mediaSession&&navigator.mediaSession.metadata;"
    "s=JSON.stringify({p:!m.paused&&!m.ended,v:m.tagName==='VIDEO',t:String((md&&md.title)||document.title||'').slice(0,150),"
    "a:String((md&&md.artist)||location.hostname||'').slice(0,100),c:Math.max(0,Math.round(m.currentTime*1000)),"
    "d:isFinite(m.duration)?Math.round(m.duration*1000):0})}"
    "if(s!==last){last=s;try{mainlineMedia(s)}catch(x){}}};"
    "window.__mainlineMediaReport=()=>{last=null;tell()};"
    "for(const n of ['play','playing','pause','ended','seeked','durationchange','emptied'])document.addEventListener(n,()=>setTimeout(tell,0),true);"
    "window.__mainlineMediaDo=(op,v)=>{const m=pick();if(op==='next'||op==='previous'){const done=!document.dispatchEvent(new CustomEvent("
    "'mainline-media-action',{detail:op==='next'?'nexttrack':'previoustrack',cancelable:true}));if(op==='previous'&&m&&!done)m.currentTime=0;return}"
    "if(op==='pause'){held=all().filter(e=>!e.paused&&!e.ended);held.forEach(e=>e.pause());return}"
    "if(op==='play'){const back=held.filter(e=>e.isConnected);held=[];(back.length?back:(m?[m]:[])).forEach(e=>e.play().catch(()=>{}));return}"
    "if(m&&op==='seek')m.currentTime=v/1000}})()")
MEDIA_ACTIONS = (
    "(()=>{const s=navigator.mediaSession;if(!s||!s.setActionHandler)return;const h={};const f=s.setActionHandler.bind(s);"
    "s.setActionHandler=(a,fn)=>{h[a]=fn;return f(a,fn)};"
    "document.addEventListener('mainline-media-action',e=>{const fn=h[e.detail];if(fn){e.preventDefault();try{fn({action:e.detail})}catch(x){}}},true)})()")
# This binding follows presented video frames independently of the media card's
# audio selection. The receiver expires the lease when presentation stalls.
VIDEO_IDLE_WATCH = """(() => {
    if (window.__mainlineVideoIdleWatch) return;
    window.__mainlineVideoIdleWatch = true;
    const pending = new Map(), frames = new Map(), intersecting = new Set();
    let active = false, reportedAt = -Infinity, checkedAt = -Infinity;

    function visible(video) {
        if (document.visibilityState !== 'visible' || !video.isConnected ||
            video.paused || video.ended || !video.videoWidth ||
            !video.checkVisibility({opacityProperty: true, visibilityProperty: true})) return false;
        return intersecting.has(video);
    }

    function report(now) {
        checkedAt = now;
        let playing = false;
        for (const [video, presentedAt] of frames) {
            if (now - presentedAt >= 1800 || !visible(video)) frames.delete(video);
            else playing = true;
        }
        if (playing !== active || (playing && now - reportedAt >= 650)) {
            active = playing;
            reportedAt = now;
            mainlineVideoIdle(playing ? '1' : '0');
        }
    }

    // The implicit root includes clipping by the embedding frames, even across processes.
    const intersection = new IntersectionObserver(entries => {
        for (const {target, intersectionRect: box} of entries) {
            if (pending.has(target) && box.width > 0 && box.height > 0) intersecting.add(target);
            else intersecting.delete(target);
        }
        report(performance.now());
    }, {threshold: [0, Number.EPSILON]});

    function stop(video) {
        if (!pending.has(video)) return;
        video.cancelVideoFrameCallback(pending.get(video));
        pending.delete(video);
        frames.delete(video);
        intersecting.delete(video);
        intersection.unobserve(video);
        report(performance.now());
    }

    function watch(video) {
        if (!(video instanceof HTMLVideoElement) || pending.has(video) ||
            !video.requestVideoFrameCallback || video.paused || video.ended) return;
        intersection.observe(video);
        const painted = now => {
            if (!video.isConnected || video.paused || video.ended) {
                stop(video);
                return;
            }
            frames.set(video, now);
            if (now - checkedAt >= (active ? 650 : 150)) report(now);
            pending.set(video, video.requestVideoFrameCallback(painted));
        };
        pending.set(video, video.requestVideoFrameCallback(painted));
    }

    for (const event of ['playing', 'seeked', 'canplay'])
        document.addEventListener(event, event => watch(event.target), true);
    for (const event of ['pause', 'ended', 'emptied', 'waiting', 'seeking'])
        document.addEventListener(event, event => stop(event.target), true);
    document.addEventListener('visibilitychange', () => report(performance.now()));
    window.addEventListener('pagehide', () => {
        for (const video of pending.keys()) stop(video);
    });
    document.querySelectorAll('video').forEach(watch);
})()"""
# Paste from the renderer's clipboard (browser.py's mainlinePaste, in the session's world): p<ticket> binds the
# request to the editable element focused now; P<ticket> <text> inserts the text only into that same element,
# still focused. The text is an argument of the call, never part of a script's source.
PASTE_SCRIPT = '''(() => {
    if (window.__mainlinePaste) return;
    function activeEditable() {
        let root = document;
        while (root) {
            const node = root.activeElement;
            if (!node || !node.getClientRects().length ||
                node.ownerDocument.defaultView.getComputedStyle(node).visibility !== 'visible')
                return null;
            if (node.shadowRoot && node.shadowRoot.activeElement)
                root = node.shadowRoot;
            else if (node.localName === 'iframe' || node.localName === 'frame')
                root = node.contentDocument;
            else if (node.isContentEditable || (node.matches('input, textarea') && !node.disabled && !node.readOnly))
                return node;
            else
                return null;
        }
        return null;
    }
    let request = null;
    window.__mainlinePaste = (ticket, commit, value) => {
        if (!commit) {
            if (request) request.cancel();
            const target = activeEditable();
            if (!target) return false;
            const controller = new AbortController();
            const stop = () => { controller.abort(); clearTimeout(timer); request = null; };
            const timer = setTimeout(stop, 5000);
            target.addEventListener('blur', stop, {once: true, signal: controller.signal});
            request = {ticket, target, cancel: stop};
            return true;
        }
        const requested = request;
        if (!requested || requested.ticket !== ticket) return false;
        requested.cancel();
        const target = activeEditable();
        return target === requested.target && target.ownerDocument.execCommand('insertText', false, value);
    };
})()'''
# Chromium, where the donor (Recovery) finds it: its own directory on Arch and Debian, Fedora's otherwise.
ENGINES = ('/usr/lib/chromium/chromium', '/usr/lib64/chromium-browser/chromium-browser')
SANDBOX_HELPERS = ('/usr/lib/chromium/chrome-sandbox', '/usr/lib64/chromium-browser/chrome-sandbox')
FRAMES_FD = 6
SEARCH = 'https://www.google.com/search?q='
TAP_SLOP = 8
WHEEL_PIXELS = 4      # CSS pixels per unit of the renderer's wheel value (Wayland axis units)


def engine_path(candidates=ENGINES):
    return next((path for path in candidates if os.access(path, os.X_OK)), None)


def available_mib(path='/proc/meminfo'):
    """The kernel's MemAvailable in MiB, or None when it cannot be read."""
    try:
        with open(path, encoding='ascii') as meminfo:
            for line in meminfo:
                if line.startswith('MemAvailable:'):
                    return int(line.split()[1]) // 1024
    except (OSError, ValueError, IndexError):
        pass
    return None


def tabs_to_close(tabs, keep, available):
    """The live UI tabs (TABS: tab -> targets, least recent first) that leave now: past LIVE_TABS the oldest
    ones, and one more while less than LIVE_FREE_MIB is AVAILABLE. KEEP, the tab in use, never leaves."""
    others = [tab for tab in tabs if tab != keep]
    leave = others[:max(0, len(tabs) - LIVE_TABS)]
    if available is not None and available < LIVE_FREE_MIB and len(leave) < len(others):
        leave.append(others[len(leave)])
    return leave


def address(text):
    """What was typed in the address bar: an HTTP(S) address as it is, a host with https://, anything
    else as a search (browser_policy.address of the WebKit browser, unchanged)."""
    text = text.strip()
    if not text or len(text) > 2048 or any(ord(c) < 32 for c in text):
        raise ValueError('Enter an address or search')
    # A bracketed IPv6 destination without a scheme belongs in the address
    # handler too. Sending a local address and its path to a search leaks both.
    if (re.match(r'^\[[0-9a-fA-F.]*:', text) or
            re.fullmatch(r'(?:localhost|[\w-]+(?:\.[\w-]+)+)(?::\d+)?(?:[/?#][^\s]*)?', text)):
        text = 'https://' + text
    parts = urlsplit(text)
    if parts.scheme in ('http', 'https'):
        authority = parts.netloc
        if (not parts.hostname or parts.username is not None or any(c.isspace() for c in authority) or
                (authority.startswith('[') and not re.fullmatch(r'\[[^\]]+\](?::[0-9]+)?', authority))):
            raise ValueError('Enter an HTTP or HTTPS address')
        # urlsplit defers validation of nonnumeric and out-of-range ports.
        _ = parts.port
        return text
    if parts.scheme:
        raise ValueError('Enter an HTTP or HTTPS address')
    return SEARCH + quote_plus(text)


# The sandbox: on wherever the kernel gives user namespaces (or Chromium's setuid helper exists).
def namespaces_available():
    """Whether this process may create a user namespace, tried in a child that then ends."""
    try:
        pid = os.fork()
    except OSError:
        return False
    if pid == 0:
        try:
            os.unshare(os.CLONE_NEWUSER | os.CLONE_NEWPID | os.CLONE_NEWNET)
            os._exit(0)
        except BaseException:  # noqa: BLE001 - the child only answers with its status
            os._exit(1)
    try:
        _, status = os.waitpid(pid, 0)
    except ChildProcessError:
        return False
    return os.waitstatus_to_exitcode(status) == 0


def setuid_helper(candidates=SANDBOX_HELPERS):
    for path in candidates:
        try:
            info = os.stat(path)
        except OSError:
            continue
        if info.st_uid == 0 and info.st_mode & 0o4000 and info.st_mode & 0o001:
            return path
    return None


def tracer(status=Path('/proc/self/status'), proc=Path('/proc')):
    """The command name of the process that traces this one, '' when none does."""
    try:
        fields = dict(line.split(':', 1) for line in status.read_text().splitlines() if ':' in line)
        pid = int(fields.get('TracerPid', '0'))
        return (proc / str(pid) / 'comm').read_text().strip() if pid > 0 else ''
    except (OSError, ValueError):
        return ''


def sandbox_impossible(environ=None, namespaces=namespaces_available, traced=tracer):
    """Why Chromium's sandbox cannot exist here, or '' where it can or must.

    The Android preview runs the shell as a PRoot guest inside the Termux app
    (shell/preview/termux.sh). PRoot is a ptrace path translator, not a kernel
    container: its guest has no user namespaces and no setuid helper, so
    Chromium's zygote cannot sandbox its renderers and exits before the first
    page. There the Browser may run Chromium with --no-sandbox, and only there:

    - the session must be the Android preview (termux.sh sets the variable),
    - the kernel must report PRoot as this process's tracer (a variable alone
      proves nothing), and
    - the namespaces must really fail to start, so a guest that gains them
      keeps the sandbox.

    The risk, stated plainly: web content then runs in processes that hold the
    preview user's whole guest (its files, its session bus). A compromised page
    process is contained only by Android's own application sandbox around
    Termux. Every other system keeps the sandbox, and one whose kernel refuses
    it gets no Browser (exit 78).
    """
    environ = os.environ if environ is None else environ
    if environ.get('MAINLINE_SHELL_ANDROID_PREVIEW') != '1' or traced() != 'proot':
        return ''
    if namespaces():
        return ''
    return 'PRoot guest of the Android preview without user namespaces'


def sandbox_policy(environ=None, namespaces=namespaces_available, helper=setuid_helper, traced=tracer, log=None):
    """The startup decision: 'sandboxed', 'unsandboxed-preview' or 'denied'."""
    environ = os.environ if environ is None else environ
    log = log or sys.stderr
    reason = sandbox_impossible(environ, namespaces, traced)
    if reason:
        print(f'Mainline Browser: the Chromium sandbox is OFF: {reason}. '
              'Pages run with the rights of this preview user.', file=log, flush=True)
        return 'unsandboxed-preview'
    if namespaces() or helper():
        return 'sandboxed'
    print('Mainline Browser: no user namespaces and no setuid chrome-sandbox: the sandbox cannot start, '
          'so the browser does not.', file=log, flush=True)
    return 'denied'


HOST_PATTERN = r'[\w.*\-\[\]:]+'
HOST_RULE = re.compile(rf'MAP {HOST_PATTERN} ~?{HOST_PATTERN}|EXCLUDE {HOST_PATTERN}')


def host_rules_valid(rules):
    """The tests' --host-resolver-rules: MAP and EXCLUDE entries only, nothing else on Chromium's command line."""
    return bool(rules) and len(rules) <= 512 and all(HOST_RULE.fullmatch(part.strip()) for part in rules.split(','))


def engine_arguments(executable, profile, cache, mobile, sandboxed=True, environ=None, size=(1080, 2058)):
    environ = os.environ if environ is None else environ
    gpu = environ.get('MAINLINE_SHELL_WEB_GPU') == '1'
    graphics = (['--enable-gpu', '--ignore-gpu-blocklist', '--enable-gpu-rasterization'] if gpu else ['--disable-gpu'])
    isolation = []
    if mobile:
        # The phone keeps the Recovery's choice (2026-11-21, Cloudflare's check failed with frames of other
        # sites in processes of their own). The PC keeps Chromium's site isolation (the owner, 2026-12-05).
        isolation = ['--disable-site-isolation-trials', '--disable-features=IsolateOrigins,site-per-process']
    rules = environ.get('MAINLINE_SHELL_BROWSER_HOST_RULES', '')
    return [executable, '--remote-debugging-pipe', '--ozone-platform=wayland', '--kiosk', '--app=about:blank',
            '--disable-backgrounding-occluded-windows', '--disable-renderer-backgrounding',
            # The page's density comes from its device metrics, set per viewport: the window is in device pixels.
            '--force-device-scale-factor=1', f'--window-size={size[0]},{size[1]}',
            *graphics, '--no-first-run', '--no-default-browser-check', '--disable-background-networking',
            '--disable-dev-shm-usage', '--password-store=basic',
            # The control pipe alone sets navigator.webdriver, which YouTube takes for a bot (Recovery, 2026-11-20).
            '--disable-blink-features=AutomationControlled',
            f'--disk-cache-dir={cache}', '--enable-logging=stderr', '--log-level=2',
            *isolation, *([] if sandboxed else ['--no-sandbox']),
            # Tests only: no name resolves but the ones they serve themselves.
            *([f'--host-resolver-rules={rules}'] if host_rules_valid(rules) else []),
            f'--user-data-dir={profile}']


ADDRESS = re.compile(r'\b[a-z][a-z0-9+.-]*://\S+', re.I)


def forward_errors(fd, limit=200, out=None):
    """Chromium's errors to the session's log (Recovery, 2026-11-20): only its ERROR and FATAL lines,
    addresses masked, at most LIMIT of them. Reads FD to its end in a thread of its own."""
    def pump():
        count = 0
        with os.fdopen(fd, 'rb') as stream:
            for raw in stream:
                line = raw.decode('utf-8', 'replace').rstrip()
                if (count < limit and (':ERROR:' in line or ':FATAL:' in line) and ':ERROR:dbus/' not in line
                        and 'No current XKB state' not in line):
                    count += 1
                    print('browser: ' + ADDRESS.sub('<address>', line)[:300], file=out or sys.stderr, flush=True)
    thread = threading.Thread(target=pump, daemon=True)
    thread.start()
    return thread


PR_SET_PDEATHSIG = 1


def die_with_parent():
    try:
        ctypes.CDLL(None, use_errno=True).prctl(PR_SET_PDEATHSIG, signal.SIGTERM, 0, 0, 0)
    except (OSError, AttributeError):
        pass


def start_engine(arguments, environ):
    incoming, writer = os.pipe()
    reader, outgoing = os.pipe()
    errors, error_writer = os.pipe()
    pid = os.fork()
    if not pid:
        try:
            die_with_parent()
            # Duplicate them first: a pipe end can already be fd 2, 3 or 4.
            a, b, e = [fcntl.fcntl(fd, fcntl.F_DUPFD_CLOEXEC, 8) for fd in (incoming, outgoing, error_writer)]
            os.dup2(a, 3)
            os.dup2(b, 4)
            null = os.open('/dev/null', os.O_RDWR)
            os.dup2(null, 0)
            os.dup2(null, 1)
            os.dup2(e, 2)
            os.closerange(5, 65536)
            os.execve(arguments[0], arguments, environ)
        finally:
            os._exit(127)
    os.close(incoming)
    os.close(outgoing)
    os.close(error_writer)
    forward_errors(errors)
    return pid, reader, writer


def start_compositor(program, runtime):
    """The off-screen Wayland compositor that draws into fd 5 and tells the renderer on fd 6 (FRAMES_FD)."""
    compositor, child = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    process = None
    try:
        with child:
            env = {'XDG_RUNTIME_DIR': runtime, 'PATH': '/usr/bin:/bin'}
            if os.environ.get('MAINLINE_SHELL_WEB_GPU') == '1':
                env['A22X_WEB_GPU'] = '1'
            process = subprocess.Popen([program, str(child.fileno()), str(FRAMES_FD)], stdin=subprocess.DEVNULL,
                                       pass_fds=(child.fileno(), 5, FRAMES_FD), env=env, preexec_fn=die_with_parent)
        compositor.settimeout(5)
        if compositor.recv(2) == b'S':
            compositor.settimeout(None)
            return compositor, process
    except OSError:
        pass
    if process is not None and process.poll() is None:
        process.kill()
        process.wait()
    compositor.close()
    return None, None


def queue_command(queue, packet):
    if len(queue) < PENDING_COMMANDS:
        queue.append(packet)
    elif packet.startswith(b'I'):
        # The UI waits for the latest selection's acknowledgement. Ordinary
        # commands keep their order and one overflow slot holds that selection.
        if len(queue) == PENDING_COMMANDS:
            queue.append(packet)
        else:
            queue[-1] = packet


def parse_viewport(value, slot_pixels):
    """v<generation> <w> <h> [<pw> <ph>]: the page's CSS size and the device pixels it is drawn at."""
    parts = value.split()
    if len(parts) not in (3, 5) or not all(part.isdecimal() and len(part) <= 10 for part in parts):
        raise ValueError('Invalid browser viewport')
    generation, width, height = map(int, parts[:3])
    pixel_width, pixel_height = map(int, parts[3:]) if len(parts) == 5 else (width, height)
    if (not 0 < generation <= 0xffffffff or not 1 <= width <= MAX_VIEWPORT_EDGE or not 1 <= height <= MAX_VIEWPORT_EDGE
            or not 16 <= pixel_width <= MAX_PIXEL_EDGE or not 16 <= pixel_height <= MAX_PIXEL_EDGE
            or pixel_width * pixel_height > slot_pixels or pixel_width > 4 * width or pixel_height > 4 * height):
        raise ValueError('Invalid browser viewport')
    return generation, width, height, pixel_width, pixel_height


def run(executable, compositor_program, profile, cache, *, mobile=False, sandboxed=True, history=None,
        downloads=None, slot_pixels=None):
    control = socket.socket(fileno=0)
    if slot_pixels is None:
        slot_pixels = os.fstat(5).st_size // 8
    runtime = tempfile.mkdtemp(prefix='mainline-web.', dir=os.environ.get('XDG_RUNTIME_DIR') or None)
    compositor, compositor_process = start_compositor(compositor_program, runtime)
    try:
        os.close(FRAMES_FD)  # the compositor keeps its own copy
    except OSError:
        pass
    if compositor is None:
        raise RuntimeError('Browser compositor did not start')
    environ = {key: value for key, value in os.environ.items()
               if not key.startswith(('MAINLINE_SHELL_', 'A22X_', 'WAYLAND_', 'GDK_', 'GTK_', 'QT_'))
               and key not in ('DISPLAY', 'LD_PRELOAD', 'LD_LIBRARY_PATH', 'PYTHONHOME', 'PYTHONPATH')}
    # Chromium's window is the compositor's only client; the session's XDG_RUNTIME_DIR stays (sound, D-Bus).
    environ['WAYLAND_DISPLAY'] = os.path.join(runtime, 'mainline-web')
    engine, reader, writer = start_engine(engine_arguments(executable, profile, cache, mobile, sandboxed), environ)
    try:
        return serve(control, compositor, reader, writer, mobile=mobile, history=history, downloads=downloads,
                     slot_pixels=slot_pixels)
    finally:
        for process in (engine,):
            try:
                os.kill(process, signal.SIGTERM)
            except OSError:
                pass
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline:
            try:
                if os.waitpid(engine, os.WNOHANG)[0]:
                    break
            except ChildProcessError:
                break
            time.sleep(0.05)
        else:
            try:
                os.kill(engine, signal.SIGKILL)
                os.waitpid(engine, 0)
            except OSError:
                pass
        if compositor_process.poll() is None:
            compositor_process.terminate()
            try:
                compositor_process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                compositor_process.kill()
                compositor_process.wait()
        try:
            for name in os.listdir(runtime):
                os.unlink(os.path.join(runtime, name))
            os.rmdir(runtime)
        except OSError:
            pass


def serve(control, compositor, reader, writer, *, mobile=False, history=None, downloads=None, slot_pixels=None):
    """The session's loop: the renderer's commands to Chromium, Chromium's events to the renderer."""
    serial = 0
    session = None
    tab_ready = False
    pending = {}
    incoming = bytearray()
    visible = True
    video_contexts = {}
    video_reported = False
    queue = deque()
    active_tab = None
    active_request = None  # the renderer's selection that made active_tab current
    selection = None
    pending_window = None  # a window a page opened, offered to the renderer as a card (Q)
    next_tab_target = None # accepted (q1): the next new card adopts it
    tabs = {}  # UI tab ID -> popup ancestry and current Chromium target, least recent first
    evicted = set()
    sessions = {}  # CDP stays attached to hidden pages, including their document scripts
    video_frames = {}  # frame session -> (parent session, owning page session, target)
    titles = {}
    visited = {}   # UI tab ID -> the last page counted for it (a reload is the same visit)
    startup_target = None
    activation = 0
    main_frame = None
    world = None
    world_asked = False
    location_until = next_location = 0
    pending_loader = None
    active_target = None
    ua_override = desktop_ua = None
    touching = False
    touch_start = [0, 0, False]
    pressed = False
    last_click = [0.0, 0, 0, 0]  # time, x, y, count
    loading = False
    shown_title = None
    desktop_site = False
    dark = False
    fullscreen = False
    focused = False
    paste_ticket = None
    focus_checks = []
    world_waiting = deque()
    viewport = None   # (generation, CSS width, CSS height, pixel width, pixel height)
    next_memory = time.monotonic() + LIVE_CHECK_EVERY

    def send(message):
        control.send(message[:2080])

    def report_video(renew=False):
        nonlocal video_reported
        playing = visible and bool(video_contexts)
        if playing != video_reported or (playing and renew):
            send(b'B1' if playing else b'B0')
            video_reported = playing

    def clear_video():
        video_contexts.clear()
        report_video()

    def call(method, params=None, *, tab=True, reply=None, target_session=None, scoped=False):
        nonlocal serial
        serial += 1
        msg = dict(id=serial, method=method, params=params or {})
        if tab:
            msg['sessionId'] = target_session or session
        if reply:
            pending[serial] = (method, activation if tab or scoped else None, reply)
        packet = memoryview(json.dumps(msg).encode() + b'\0')
        while packet:
            packet = packet[os.write(writer, packet):]

    def attach_video_frames(scope):
        # Auto-attach only out-of-process frames. Application tabs and workers retain
        # their existing lifecycle, and a frame can navigate before the watcher is installed.
        call('Target.setAutoAttach', dict(autoAttach=True, waitForDebuggerOnStart=False, flatten=True,
                                         filter=[dict(type='iframe'), dict(exclude=True)]),
             target_session=scope)

    def clear_video_scope(scope, context=None):
        for key in tuple(video_contexts):
            if key[0] == scope and (context is None or key[1] == context):
                del video_contexts[key]
        report_video()

    def detach_video_frames(scope):
        detached = [scope]
        for parent in detached:
            detached.extend(frame for frame, (owner, _, _) in video_frames.items() if owner == parent)
        for frame in detached:
            video_frames.pop(frame, None)
            clear_video_scope(frame)

    def set_loading(value):
        nonlocal loading
        if value != loading:
            loading = value
            send(b'L1' if value else b'L0')

    def has_parent():
        return len(tabs[active_tab]) > 1

    def trim_tabs():
        for tab in tabs_to_close(tabs, active_tab, available_mib()):
            close_tab(tab)
            evicted.add(tab)

    def send_title(title):
        nonlocal shown_title
        if title != shown_title:
            shown_title = title
            send(b'W' + title[:300].encode()[:600])

    def ask_title():
        """The document's title once it is parsed: the engine's target list can still name the address."""
        target = active_target

        def told(result):
            info = result.get('targetInfo') or {}
            if target == active_target and info.get('targetId') == target:
                titles[target] = str(info.get('title') or '')
                send_title(titles[target])
        call('Target.getTargetInfo', dict(targetId=target), tab=False, scoped=True, reply=told)

    def resend_title():
        nonlocal shown_title
        if tab_ready and active_target in titles:
            shown_title = None
            send_title(titles[active_target])

    def leave_target():
        nonlocal touching, pressed
        if not session:
            return
        if touching:
            call('Input.dispatchTouchEvent', dict(type='touchCancel', touchPoints=[]))
            touching = False
        pressed = False
        if fullscreen:
            in_world('document.fullscreenElement&&document.exitFullscreen()')
            set_fullscreen(False)
        in_world("window.__mainlineMediaDo&&window.__mainlineMediaDo('pause',0)")
        call('Page.setWebLifecycleState', dict(state='frozen'))

    def activate(target, restore=None, discarded=False):
        nonlocal active_target, activation, session, tab_ready, main_frame, world, world_asked
        nonlocal location_until, next_location, pending_loader, paste_ticket
        clear_video()
        active_target, tab_ready = target, False
        activation += 1
        paste_ticket = None
        focus_checks.clear()
        location_until, next_location, pending_loader = 0, 0, None
        main_frame, world, world_asked = None, None, False
        world_waiting.clear()
        session = sessions.get(target)

        def show(_result):
            call('Page.getFrameTree', reply=lambda tree: ready_tab(tree, restore, discarded))

        def configure():
            call('Page.setWebLifecycleState', dict(state='active'))
            call('Target.activateTarget', dict(targetId=target), tab=False, scoped=True,
                 reply=lambda _: apply_metrics(reply=show))

        def attached(result):
            nonlocal session
            session = sessions[target] = result['sessionId']
            call('Page.enable')
            call('Runtime.enable')  # for the bindings' calls
            call('Runtime.addBinding', dict(name='mainlineFullscreen', executionContextName=WORLD))
            call('Runtime.addBinding', dict(name='mainlineMedia', executionContextName=WORLD))
            call('Runtime.addBinding', dict(name='mainlineVideoIdle', executionContextName=WORLD))
            call('Page.addScriptToEvaluateOnNewDocument', dict(source=MEDIA_WATCH, worldName=WORLD))
            call('Page.addScriptToEvaluateOnNewDocument', dict(source=VIDEO_IDLE_WATCH, worldName=WORLD))
            call('Page.addScriptToEvaluateOnNewDocument', dict(source=MEDIA_ACTIONS))
            call('Page.addScriptToEvaluateOnNewDocument', dict(source=FULLSCREEN_WATCH, worldName=WORLD))
            call('Page.addScriptToEvaluateOnNewDocument', dict(source=PASTE_SCRIPT, worldName=WORLD))
            attach_video_frames(session)
            if mobile:
                call('Page.addScriptToEvaluateOnNewDocument', dict(source=MEDIA_CAP))
            configure()

        if session:
            configure()
        else:
            call('Target.attachToTarget', dict(targetId=target, flatten=True), tab=False, scoped=True, reply=attached)

    def close_tab(tab):
        for target in reversed(tabs.pop(tab, [])):
            scope = sessions.pop(target, None)
            if scope:
                detach_video_frames(scope)
            titles.pop(target, None)
            call('Target.closeTarget', dict(targetId=target), tab=False)
        visited.pop(tab, None)
        evicted.discard(tab)

    def select_tab(tab, request, restore):
        nonlocal active_tab, active_target, activation, selection, session, startup_target, tab_ready
        nonlocal active_request, next_tab_target
        clear_video()
        leave_target()
        active_tab, selection, tab_ready, active_request = tab, request, False, request
        active_target = session = None
        activation += 1
        active = tabs.pop(tab, None)
        if active:
            tabs[tab] = active
            activate(active[-1])
            return
        discarded = tab in evicted
        evicted.discard(tab)

        def created(target):
            tabs[tab] = [target]
            trim_tabs()
            activate(target, restore, discarded)

        if next_tab_target:
            # The window a page opened (its opener and its first navigation are kept) becomes this card.
            target, next_tab_target = next_tab_target, None
            restore = None
            created(target)
        elif startup_target:
            target, startup_target = startup_target, None
            created(target)
        else:
            call('Target.createTarget', dict(url='about:blank', background=True), tab=False,
                 reply=lambda result: created(result['targetId']))

    def ensure_world():
        nonlocal world_asked
        if world is not None or world_asked or not main_frame:
            return
        world_asked = True
        frame = main_frame

        def created(result):
            nonlocal world, world_asked
            world_asked = False
            if frame == main_frame:
                world = result.get('executionContextId')
                in_world(FULLSCREEN_WATCH)
                in_world(MEDIA_WATCH + ";window.__mainlineMediaReport()")
                in_world(VIDEO_IDLE_WATCH)
                in_world(PASTE_SCRIPT)
                while world_waiting and world is not None:
                    world_waiting.popleft()()
        call('Page.createIsolatedWorld', dict(frameId=frame, worldName=WORLD), reply=created)

    def in_world(expression, reply=None, wait=False):
        """EXPRESSION in the session's world; False while that world is not there yet. A command the user
        gave (WAIT: leave full screen, the media controls) runs when the world comes."""
        ensure_world()
        if world is None:
            if wait and len(world_waiting) < 8:
                world_waiting.append(lambda: in_world(expression, reply))
            return False
        call('Runtime.evaluate', dict(expression=expression, contextId=world, returnByValue=True), reply=reply)
        return True

    def page_size():
        """The page's CSS size: the viewport's own, or the phone's "desktop site" 980 pixels wide."""
        if viewport is None:
            return None
        _, width, height, _, _ = viewport
        if mobile and desktop_site and not fullscreen and width < DESKTOP_WIDTH:
            return DESKTOP_WIDTH, max(1, round(height * DESKTOP_WIDTH / width))
        return width, height

    def page_point(x, y):
        """A point of the renderer's viewport (its CSS pixels) as the page's own, or None outside."""
        if viewport is None:
            return None
        _, width, height, _, _ = viewport
        if not (0 <= x < width and 0 <= y < height):
            return None
        css_width, _ = page_size()
        return x * css_width / width, y * css_width / width

    def apply_metrics(reply=None):
        """The window already has the viewport's CSS size at its device scale (the compositor's fractional
        scale). The phone emulates a phone's screen and touch, or a 980 pixel wide desktop site in it."""
        size = page_size()
        if size is not None and mobile:
            width, height = size
            _, css_width, _, pixel_width, _ = viewport
            call('Emulation.setDeviceMetricsOverride',
                 dict(width=width, height=height, screenWidth=width, screenHeight=height,
                      deviceScaleFactor=pixel_width / width, scale=css_width / width,
                      mobile=not desktop_site or fullscreen))
        if mobile:
            call('Emulation.setTouchEmulationEnabled', dict(enabled=True, maxTouchPoints=1))
        call('Emulation.setFocusEmulationEnabled', dict(enabled=focused))
        apply_dark()
        agent = (desktop_ua if desktop_site else ua_override) if mobile else None
        if agent:
            call('Emulation.setUserAgentOverride', agent, reply=reply)
        elif reply:
            call('Runtime.evaluate', dict(expression='0', returnByValue=True), reply=reply)

    def apply_dark():
        call('Emulation.setEmulatedMedia',
             dict(features=[dict(name='prefers-color-scheme', value='dark')] if dark else []))
        call('Emulation.setAutoDarkModeOverride', dict(enabled=True) if dark else {})

    def dispatch_ready(packet):
        try:
            dispatch(packet)
        except ValueError as err:
            send(b'S' + str(err).encode()[:96])

    def drain_queue():
        while tab_ready and queue:
            dispatch_ready(queue.popleft())

    def ready_tab(tree, restore, discarded):
        nonlocal tab_ready, loading, shown_title, selection
        tab_ready = True
        if selection is not None:
            # The UI ignores old tab messages until this ordered control reply.
            send(f'I{selection}'.encode())
            selection = None
        loading, shown_title = False, None
        send(b'L0')
        send(b'M')
        show_location(tree)
        ensure_world()
        send_title(titles.get(active_target, ''))
        ask_title()
        refresh_history()
        send(b'SReady')
        if discarded and restore:
            send(b'SReloading tab to limit browser memory')
        if restore:
            dispatch_ready(b'N' + restore.encode())
        drain_queue()

    def engine_version(result):
        nonlocal ua_override, desktop_ua
        version = result['product'].split('/')[-1]
        if not re.fullmatch(r'[0-9]+(?:\.[0-9]+){3}', version):
            raise RuntimeError('Unrecognized browser engine version')
        major = version.split('.')[0]
        brands = [{'brand': 'Chromium', 'version': major}, {'brand': 'Not_A Brand', 'version': '24'}]
        full = [{'brand': 'Chromium', 'version': version}, {'brand': 'Not_A Brand', 'version': '24.0.0.0'}]
        desktop_ua = {
            'userAgent': ('Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 '
                          f'(KHTML, like Gecko) Chrome/{major}.0.0.0 Safari/537.36'),
            'platform': 'Linux x86_64',
            'userAgentMetadata': {'brands': brands, 'fullVersionList': full, 'platform': 'Linux',
                                  'platformVersion': '6.0.0', 'architecture': 'x86', 'model': '',
                                  'mobile': False, 'bitness': '64'},
        }
        # The phone names itself as Chrome on Android does (Recovery, 2026-11-20).
        ua_override = {
            'userAgent': ('Mozilla/5.0 (Linux; Android 10; K) AppleWebKit/537.36 '
                          f'(KHTML, like Gecko) Chrome/{major}.0.0.0 Mobile Safari/537.36'),
            'platform': 'Linux armv8l',
            'userAgentMetadata': {'brands': brands, 'fullVersionList': full, 'platform': 'Android',
                                  'platformVersion': '10.0.0', 'architecture': '', 'model': '',
                                  'mobile': True, 'bitness': ''},
        }
        call('Target.getTargets', tab=False, reply=initial_window)

    def initial_window(result):
        def ready(target):
            nonlocal startup_target, tab_ready
            startup_target, tab_ready = target, True
            drain_queue()

        window = next((target for target in result['targetInfos'] if target['type'] == 'page'), None)
        if window:
            ready(window['targetId'])
        else:
            call('Target.createTarget', dict(url='about:blank'), tab=False,
                 reply=lambda result: ready(result['targetId']))

    def show_location(result):
        nonlocal main_frame, location_until
        frame_info = result['frameTree']['frame']
        main_frame = frame_info['id']
        if pending_loader and frame_info.get('loaderId') == pending_loader:
            location_until = 0
        report_location(frame_info)

    def report_location(frame_info):
        failed = frame_info.get('unreachableUrl')
        url = failed or frame_info['url'] + frame_info.get('urlFragment', '')
        if url in ('chrome://new-tab-page/', 'chrome://newtab/'):
            url = 'about:blank'
        send(b'U' + url.encode()[:2048])
        # The renderer files a title under the tab's address: one told before this address is told again.
        resend_title()
        if failed:
            send(b'SPage failed to load')

    def count_visit(result):
        """A finished load of the tab in use: one visit of its site (browser_history)."""
        frame_info = result['frameTree']['frame']
        if history is None or frame_info.get('unreachableUrl') or active_tab is None:
            return
        url = frame_info['url'] + frame_info.get('urlFragment', '')
        if history.visit(url, visited.get(active_tab)):
            visited[active_tab] = url

    def refresh_history(direction=0):
        def updated(result):
            index, entries = result['currentIndex'], result['entries']
            # Chromium can create several startup entries before the first web page.
            first_page = next((i for i, entry in enumerate(entries)
                               if urlsplit(entry['url']).scheme in ('http', 'https')), len(entries))
            back, forward = has_parent() or index > first_page, index + 1 < len(entries)
            send(f'H{int(back)}{int(forward)}'.encode())
            if direction < 0 and index <= first_page and has_parent():
                call('Target.closeTarget', dict(targetId=active_target), tab=False)
            elif direction and first_page <= index + direction < len(entries):
                call('Page.navigateToHistoryEntry', dict(entryId=entries[index + direction]['id']))
        call('Page.getNavigationHistory', reply=updated)

    def set_fullscreen(value):
        """Tell the shell when to change the native viewport for DOM fullscreen."""
        nonlocal fullscreen
        if value == fullscreen:
            return
        fullscreen = value
        send(b'VN' if value else b'V0')

    def set_dark(value):
        nonlocal dark
        if value != dark:
            dark = value
            if session:
                apply_dark()

    def set_desktop_site(value):
        nonlocal desktop_site
        if value != desktop_site:
            desktop_site = value
            if session:
                apply_metrics()
                set_loading(True)
                call('Page.reload')

    def set_focus(value):
        nonlocal focused, paste_ticket
        if value != focused:
            focused = value
            paste_ticket = None
            if session:
                call('Emulation.setFocusEmulationEnabled', dict(enabled=focused))

    def set_viewport(value):
        nonlocal viewport, touching, pressed
        viewport = parse_viewport(value, slot_pixels)
        generation, width, height, pixel_width, pixel_height = viewport
        scale120 = min(480, max(120, round(pixel_width * 120 / width)))
        compositor.send(b'S%d %d %d %d %d %d' % (pixel_width, pixel_height, generation, width, height, scale120))
        touching = pressed = False
        if session:
            apply_metrics()

    # K1/K0: a field of the page has the focus after a tap (Recovery, 2026-11-20): the phone shows its keyboard.
    FOCUS_BEFORE = "window.__mainlineFocus=document.activeElement,0"
    FOCUSED = ("(()=>{let e=document.activeElement;while(e&&e.shadowRoot&&e.shadowRoot.activeElement)e=e.shadowRoot.activeElement;"
               "if(!e)return false;let typed=e.isContentEditable;const t=(e.tagName||'').toLowerCase();"
               "if(t==='textarea')typed=!e.readOnly&&!e.disabled;else if(t==='input')typed=!e.readOnly&&!e.disabled&&"
               "!/^(button|submit|checkbox|radio|range|color|file|image|reset|hidden)$/i.test(e.type||'');"
               "if(!typed)return false;if(document.activeElement!==window.__mainlineFocus)return true;"
               "const p=window.__mainlineTap,h=p&&document.elementFromPoint(p[0],p[1]);return !!h&&(e===h||e.contains(h)||h.contains(e))})()")

    def check_focus(again=True):
        def answered(result):
            value = bool(result.get('result', {}).get('value'))
            send(b'K1' if value else b'K0')
        if not in_world(FOCUSED, reply=answered):
            send(b'K0')
        if again:
            focus_checks.append(time.monotonic() + 0.3)

    def mouse(kind, x, y, **extra):
        call('Input.dispatchMouseEvent', dict(type=kind, x=x, y=y, **extra))

    def dispatch(packet):
        nonlocal location_until, next_location, pending_loader, touching, pressed, paste_ticket
        op, value = chr(packet[0]), packet[1:].decode()
        if op == 'I':
            request, tab, restore = (value.split(' ', 2) + [''])[:3]
            request, tab = int(request), int(tab)
            if min(request, tab) < 1 or max(request, tab) > 0xffffffff:
                return
            select_tab(tab, request, restore or None)
        elif op == 'O':
            if value:
                tab = int(value)
                if tab != active_tab:
                    close_tab(tab)
            else:
                for tab in set(tabs) - {active_tab}:
                    close_tab(tab)
                evicted.clear()
        elif op == 'L' and value in ('0', '1'):
            set_dark(value == '1')
        elif op == 'Y' and value in ('0', '1'):
            set_desktop_site(value == '1')
        elif op == 'v':
            set_viewport(value)
        elif op == 'k' and value in ('0', '1'):
            set_focus(value == '1')
        elif op == 'C':
            # Clear browsing data: cookies, the page cache, site storage and the visit record.
            call('Storage.clearCookies', tab=False)
            if session:
                call('Network.clearBrowserCache')
            visited.clear()
            if history is not None:
                history.clear()
            send(b'SBrowsing data cleared')
        elif not session:
            return
        elif op == 'N':
            url = address(value)
            set_fullscreen(False)
            location_until, next_location = time.monotonic() + 25, 0
            pending_loader = None

            def navigated(result):
                nonlocal pending_loader
                pending_loader = result.get('loaderId')
                if result.get('errorText'):
                    set_loading(False)
                    send(b'S' + result['errorText'].encode()[:80])
                call('Page.getFrameTree', reply=show_location)
            set_loading(True)
            call('Page.navigate', dict(url=url), reply=navigated)
        elif op == 'T':
            call('Input.insertText', dict(text=value))
        elif op == 'K' and value in ('Backspace', 'Enter'):
            key = dict(key=value, code=value, windowsVirtualKeyCode=8 if value == 'Backspace' else 13)
            call('Input.dispatchKeyEvent', dict(type='rawKeyDown', **key))
            if value == 'Enter':
                call('Input.dispatchKeyEvent', dict(type='char', text='\r', **key))
            call('Input.dispatchKeyEvent', dict(type='keyUp', **key))
        elif op == 'W':
            x, y, delta = map(int, value.split())
            point = page_point(x, y)
            if point is None or abs(delta) > 4000:
                return
            mouse('mouseWheel', *point, deltaX=0, deltaY=delta * WHEEL_PIXELS)
        elif op in ('b', 'm', 'e'):
            x, y = map(int, value.split())
            point = page_point(x, y)
            if point is None:
                return
            if op == 'b':
                set_focus(True)
                now = time.monotonic()
                near = abs(point[0] - last_click[1]) <= 4 and abs(point[1] - last_click[2]) <= 4
                count = last_click[3] + 1 if near and now - last_click[0] < 0.4 else 1
                last_click[:] = [now, point[0], point[1], min(count, 3)]
                pressed = True
                mouse('mousePressed', *point, button='left', buttons=1, clickCount=last_click[3])
            elif op == 'm':
                mouse('mouseMoved', *point, button='left' if pressed else 'none', buttons=1 if pressed else 0)
            elif pressed:
                pressed = False
                mouse('mouseReleased', *point, button='left', buttons=0, clickCount=last_click[3])
        elif op in ('D', 'M'):
            x, y = map(int, value.split())
            point = page_point(x, y)
            if point is None:
                return
            if op == 'D':
                set_focus(True)
                if touching:
                    call('Input.dispatchTouchEvent', dict(type='touchCancel', touchPoints=[]))
                touching = True
                kind = 'touchStart'
                touch_start[:] = [point[0], point[1], False]
                in_world(FOCUS_BEFORE)
            elif touching:
                kind = 'touchMove'
                if abs(point[0] - touch_start[0]) > TAP_SLOP or abs(point[1] - touch_start[1]) > TAP_SLOP:
                    touch_start[2] = True
            else:
                return
            call('Input.dispatchTouchEvent', dict(type=kind, touchPoints=[dict(x=point[0], y=point[1], id=0)]))
        elif op in ('E', 'X') and touching:
            touching = False
            call('Input.dispatchTouchEvent', dict(type='touchEnd' if op == 'E' else 'touchCancel', touchPoints=[]))
            if op == 'E' and not touch_start[2]:  # a tap; a scroll leaves the keyboard as it is
                in_world('window.__mainlineTap=[%d,%d],0' % (touch_start[0], touch_start[1]))
                check_focus()
        elif op == 'X':
            if pressed:
                pressed = False
        elif op in ('B', 'G') and not value:
            refresh_history(-1 if op == 'B' else 1)
        elif op == 'R':
            set_loading(True)
            call('Page.reload')
        elif op == 'J':
            parts = value.split()
            if len(parts) == 1 and parts[0] in ('play', 'pause', 'next', 'previous'):
                in_world(f"window.__mainlineMediaDo&&window.__mainlineMediaDo('{parts[0]}',0)", wait=True)
            elif len(parts) == 2 and parts[0] == 'seek' and parts[1].isdigit() and len(parts[1]) <= 10:
                in_world(f"window.__mainlineMediaDo&&window.__mainlineMediaDo('seek',{int(parts[1])})", wait=True)
        elif op == 'F' and value == '0':
            in_world('document.fullscreenElement&&document.exitFullscreen()', wait=True)
        elif op in ('p', 'P'):
            # Paste from the renderer's own clipboard (wl_data_device): p<ticket> binds the request to the
            # page focused now; P<ticket> <text> types it there, only if nothing changed in between.
            ticket, _, text = value.partition(' ')
            if not (ticket.isascii() and ticket.isdecimal() and len(ticket) <= 10):
                return
            commit = op == 'P'
            if not commit:
                paste_ticket = (ticket, activation) if focused and visible else None
                if paste_ticket is None:
                    return
            elif paste_ticket != (ticket, activation) or not focused or not text or len(text.encode()) > CLIPBOARD_LIMIT:
                return
            else:
                paste_ticket = None

            def paste():
                call('Runtime.callFunctionOn', dict(
                    functionDeclaration='(t, c, v) => window.__mainlinePaste ? window.__mainlinePaste(t, c, v) : false',
                    executionContextId=world, returnByValue=True,
                    arguments=[dict(value=ticket), dict(value=commit), dict(value=text if commit else '')]))
            ensure_world()
            if world is not None:
                paste()
            elif len(world_waiting) < 8:
                world_waiting.append(paste)
        elif op == 'Z':
            set_fullscreen(False)
            location_until = 0
            set_loading(False)
            call('Page.navigate', dict(url='about:blank'))

    if downloads is not None:
        call('Browser.setDownloadBehavior', dict(behavior='allowAndName', downloadPath=downloads.directory(),
                                                 eventsEnabled=True), tab=False)
    call('Target.setDiscoverTargets', dict(discover=True), tab=False)
    call('Browser.getVersion', tab=False, reply=engine_version)
    while True:
        now = time.monotonic()
        if video_contexts:
            for context, deadline in tuple(video_contexts.items()):
                if now >= deadline:
                    del video_contexts[context]
            report_video()
        if tab_ready and session and now < location_until and now >= next_location:
            # Chrome can commit the first page before its lifecycle listener is attached.
            call('Page.getFrameTree', reply=show_location)
            next_location = now + 0.75
        if tab_ready and session and focus_checks and now >= focus_checks[0]:
            focus_checks.pop(0)
            check_focus(again=False)
        if len(tabs) > 1 and now >= next_memory:
            next_memory = now + LIVE_CHECK_EVERY
            trim_tabs()
        timeout = 0.75 if now < location_until else None
        if video_contexts:
            expires = min(video_contexts.values()) - now
            timeout = expires if timeout is None else min(timeout, expires)
        if focus_checks:
            timeout = max(0.0, min(timeout if timeout is not None else 1.0, focus_checks[0] - now))
        if len(tabs) > 1:
            timeout = max(0.0, min(timeout if timeout is not None else LIVE_CHECK_EVERY, next_memory - now))
        ready, _, _ = select.select([reader, control, compositor], [], [], timeout)
        if control in ready:
            packet = control.recv(CLIPBOARD_LIMIT + 32)
            if not packet or packet == b'Q':
                return 0
            if packet in (b'V0', b'V1'):
                shown = packet == b'V1'
                if visible != shown:
                    visible = shown
                    compositor.send(packet)
                    if not shown:
                        paste_ticket = None
                        clear_video()
            elif packet in (b'A', b'A0', b'A1'):
                compositor.send(packet)
            elif packet in (b'q0', b'q1'):
                # The renderer's answer to Q: a card for the page's new window, or none.
                if pending_window is not None:
                    if packet == b'q1' and next_tab_target is None:
                        next_tab_target = pending_window
                    else:
                        call('Target.closeTarget', dict(targetId=pending_window), tab=False)
                    pending_window = None
            elif packet in (b'G0', b'G1', b'P'):
                pass  # the Recovery's sign-in export: Chromium keeps the profile's cookies itself
            elif tab_ready or packet[:1] in (b'v', b'k', b'L', b'Y'):
                dispatch_ready(packet)
            else:
                queue_command(queue, packet)
        if compositor in ready:
            rendered = compositor.recv(64)
            if not rendered:
                raise RuntimeError('Browser compositor stopped')
            if rendered.startswith(b'F'):
                send(rendered)  # frames relayed when the renderer has no frame socket
        if reader not in ready:
            continue
        chunk = os.read(reader, 65536)
        if not chunk:
            raise RuntimeError('Web engine stopped')
        incoming.extend(chunk)
        if len(incoming) > 12 * 1024 * 1024:
            raise RuntimeError('Web engine message too large')
        while 0 in incoming:
            end = incoming.index(0)
            msg = json.loads(incoming[:end])
            del incoming[:end + 1]
            request = pending.pop(msg.get('id'), None)
            if request:
                method, requested_activation, callback = request
                if requested_activation is not None and requested_activation != activation:
                    continue
                if 'error' in msg:
                    if method in ('Page.getFrameTree', 'Page.getNavigationHistory'):
                        continue  # The document can change while we query it.
                    if method in ('Page.createIsolatedWorld', 'Runtime.evaluate'):
                        world, world_asked = None, False
                        continue
                    raise RuntimeError(f'Web engine command failed ({method})')
                callback(msg['result'])
            event = msg.get('method')
            data = msg.get('params', {})
            scope = msg.get('sessionId')
            video_scope = session is not None and (scope == session or
                          video_frames.get(scope, (None, None, None))[1] == session)
            if event == 'Target.attachedToTarget':
                info = data['targetInfo']
                root = video_frames[scope][1] if scope in video_frames else scope
                if info.get('type') == 'iframe' and root in sessions.values():
                    child = data['sessionId']
                    video_frames[child] = (scope, root, info['targetId'])
                    call('Runtime.enable', target_session=child)
                    call('Runtime.addBinding', dict(name='mainlineVideoIdle', executionContextName=WORLD),
                         target_session=child)
                    call('Page.addScriptToEvaluateOnNewDocument',
                         dict(source=VIDEO_IDLE_WATCH, worldName=WORLD, runImmediately=True), target_session=child)
                    attach_video_frames(child)
            elif event == 'Target.detachedFromTarget' and data.get('sessionId') in video_frames:
                detach_video_frames(data['sessionId'])
            elif event == 'Target.targetCreated':
                info = data['targetInfo']
                opener = info.get('openerId')
                if info.get('type') == 'page' and opener in sessions:
                    if (opener != active_target or not tab_ready or not visible or pending_window is not None
                            or next_tab_target is not None or active_request is None):
                        call('Target.closeTarget', dict(targetId=info['targetId']), tab=False)
                    else:
                        # A page's new window: the renderer decides whether it becomes a card of its own,
                        # as WebKit's related views did (browser.py); the selection that is current names it.
                        pending_window = info['targetId']
                        send(f'Q{active_request}'.encode())
            elif event == 'Runtime.bindingCalled' and data.get('name') == 'mainlineMedia' and tab_ready and msg.get('sessionId') == session:
                send(b'M' + str(data.get('payload') or '').encode()[:1000])
            elif event == 'Runtime.bindingCalled' and data.get('name') == 'mainlineVideoIdle' and tab_ready and video_scope:
                context = data.get('executionContextId')
                if isinstance(context, int):
                    if visible and data.get('payload') == '1':
                        video_contexts[(scope, context)] = time.monotonic() + 2.0
                        report_video(renew=True)
                    elif data.get('payload') == '0':
                        clear_video_scope(scope, context)
            elif event == 'Runtime.executionContextDestroyed' and video_scope:
                context = data.get('executionContextId')
                if isinstance(context, int):
                    clear_video_scope(scope, context)
            elif event in ('Runtime.executionContextsCleared', 'Inspector.targetCrashed') and video_scope:
                clear_video_scope(scope)
            elif event in ('Target.targetCrashed', 'Target.targetDestroyed'):
                target = data.get('targetId')
                if target == active_target:
                    clear_video()
                frame = next((frame for frame, (_, _, name) in video_frames.items() if name == target), None)
                if frame:
                    detach_video_frames(frame)
                if event == 'Target.targetDestroyed':
                    if target == pending_window:
                        pending_window = None
                    if target == next_tab_target:
                        next_tab_target = None
                    released = sessions.pop(target, None)
                    if released:
                        detach_video_frames(released)
                    titles.pop(target, None)
                    for tab, targets in tuple(tabs.items()):
                        if target not in targets:
                            continue
                        targets.remove(target)
                        if target == active_target:
                            if targets:
                                activate(targets[-1])
                            else:
                                # A script can close its own target.
                                del tabs[tab]
                                session = None
                                select_tab(tab, selection, None)
                        break
            elif event == 'Runtime.bindingCalled' and data.get('name') == 'mainlineFullscreen' and tab_ready and msg.get('sessionId') == session:
                try:
                    state = json.loads(data.get('payload') or '{}')
                except ValueError:
                    state = {}
                set_fullscreen(bool(state.get('on')) if isinstance(state, dict) else False)
            elif event == 'Target.targetInfoChanged':
                info = data['targetInfo']
                target = info['targetId']
                if target in sessions or target == active_target:
                    titles[target] = str(info.get('title') or '')
                    if target == active_target and tab_ready:
                        send_title(titles[target])
            elif (event in ('Page.frameStartedLoading', 'Page.frameStoppedLoading') and tab_ready and msg.get('sessionId') == session
                  and (main_frame is None or data.get('frameId') == main_frame)):
                set_loading(event == 'Page.frameStartedLoading')
            elif event == 'Page.domContentEventFired' and tab_ready and msg.get('sessionId') == session:
                ask_title()
            elif event == 'Page.loadEventFired' and tab_ready and msg.get('sessionId') == session:
                ask_title()
                ensure_world()
                set_loading(False)
                call('Page.getFrameTree', reply=show_location)
                call('Page.getFrameTree', reply=count_visit)
                refresh_history()
            elif event == 'Page.frameNavigated' and tab_ready and msg.get('sessionId') == session and 'parentId' not in data['frame']:
                clear_video()
                main_frame = data['frame']['id']
                world, world_asked = None, False  # a new document has a new world
                report_location(data['frame'])
                refresh_history()
            elif event == 'Page.navigatedWithinDocument' and tab_ready and msg.get('sessionId') == session and data.get('url') and data.get('frameId') == main_frame:
                send(b'U' + data['url'].encode()[:2048])
                resend_title()
                refresh_history()
            elif event == 'Browser.downloadWillBegin' and downloads is not None:
                downloads.begin(data.get('guid'), data.get('suggestedFilename'))
            elif event == 'Browser.downloadProgress' and downloads is not None:
                state = data.get('state')
                if state == 'inProgress':
                    downloads.advance(data.get('guid'), data.get('receivedBytes') or 0, data.get('totalBytes') or 0)
                elif state in ('completed', 'canceled'):
                    downloads.finish(data.get('guid'), state == 'completed')
