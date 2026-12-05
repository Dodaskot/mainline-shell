#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""WebKitGTK page engine for the Mainline Shell browser's frame/control socket."""
from contextlib import contextmanager
import mmap
import os
from pathlib import Path
import select
import socket
import subprocess
import sys
import tempfile
import time
from urllib.parse import urlsplit

from browser_downloads import Downloads
from browser_history import History
from browser_policy import address, sandbox_policy
from common import ShellError, private_directory


def stop_child(child):
    if child.poll() is None:
        child.terminate()
    try:
        child.wait(timeout=2)
    except subprocess.TimeoutExpired:
        child.kill()
        child.wait()


def serve_mapped_display():
    # The supervisor owns the socket directory even if the Browser process
    # exits without Python cleanup. Its private stdin closes with the Browser.
    os.umask(0o077)
    library = Path(__file__).resolve().parent
    runtime = private_directory(Path(os.environ.get("XDG_RUNTIME_DIR", "")))
    with tempfile.TemporaryDirectory(prefix="ml-web.", dir=runtime) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        env = {
            "HOME": str(Path.home()),
            "XDG_RUNTIME_DIR": directory,
            "XDG_CONFIG_HOME": str(config),
            # Keep the embedding window floating so GTK can match the C
            # viewport. A mobile compositor would force its output size.
            "MAINLINE_SHELL_XWAYLAND": "0",
            "WLR_BACKENDS": "headless",
            "WLR_RENDERER": "pixman",
            "WLR_HEADLESS_OUTPUTS": "1",
            "WLR_LIBINPUT_NO_DEVICES": "1",
        }
        server = subprocess.Popen([library / "mainline-compositor"], env=env,
                                  stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
        try:
            display = Path(directory) / "wayland-0"
            deadline = time.monotonic() + 2
            while not display.is_socket() and server.poll() is None:
                if select.select([sys.stdin], [], [], .025)[0] or time.monotonic() >= deadline:
                    break
            if not display.is_socket() or server.poll() is not None:
                return 1
            print(display, flush=True)
            while server.poll() is None and not select.select([sys.stdin], [], [], .25)[0]:
                pass
            return 0
        finally:
            stop_child(server)


def mapped_mobile_session(mobile):
    return (mobile and os.environ.get("MAINLINE_SHELL_DIRECT") == "1"
            and os.environ.get("MAINLINE_SHELL_SESSION_PROFILE") == "mobile"
            and os.environ.get("MAINLINE_SHELL_NESTED") == "0"
            and os.environ.get("MAINLINE_SHELL_ANDROID_PREVIEW") != "1")


@contextmanager
def mapped_display(enabled):
    if enabled:
        try:
            supervisor = subprocess.Popen([sys.executable, "-B", __file__, "--serve-mapped-display"],
                                          stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        except OSError as error:
            print(f"Mainline Browser: private display startup failed: {error}", file=sys.stderr)
        else:
            try:
                if select.select([supervisor.stdout], [], [], 3)[0]:
                    display = supervisor.stdout.readline().strip()
                    if display and Path(display).is_socket():
                        os.environ.pop("WAYLAND_SOCKET", None)
                        os.environ.update(WAYLAND_DISPLAY=display, GDK_BACKEND="wayland")
                        yield True
                        return
            finally:
                supervisor.stdin.close()
                supervisor.stdout.close()
                try:
                    supervisor.wait(timeout=4)
                except subprocess.TimeoutExpired:
                    stop_child(supervisor)
        print("Mainline Browser: using the offscreen backend", file=sys.stderr)
    yield False


if __name__ == "__main__" and sys.argv[1:] == ["--serve-mapped-display"]:
    try:
        sys.exit(serve_mapped_display())
    except (OSError, ShellError) as error:
        sys.exit(f"Mainline Browser: {error}")


WIDTH, HEIGHT = 1080, 2058
SCALE = 3
MAX_TABS = 12
MAX_VIEWPORT_EDGE = 4096
MAX_VIEWPORT_PIXELS = 3840 * 2160
CLIPBOARD_LIMIT = 65536
CLIPBOARD_WORLD = 'mainline-shell-clipboard'
CLIPBOARD_SCRIPT = '''globalThis.mainlinePaste = (() => {
    function activeEditable() {
        let root = document;
        while (root) {
            const node = root.activeElement;
            if (!node || !node.getClientRects().length ||
                node.ownerDocument.defaultView.getComputedStyle(node).visibility !== 'visible')
                return null;
            if (node.shadowRoot?.activeElement)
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
    return (ticket, commit, value) => {
        if (!commit) {
            request?.cancel();
            const target = activeEditable();
            if (!target)
                return false;
            const controller = new AbortController();
            const stop = () => {
                controller.abort();
                clearTimeout(timer);
                request = null;
            };
            const timer = setTimeout(stop, 5000);
            target.addEventListener('blur', stop, {once: true, signal: controller.signal});
            request = {ticket, target, cancel: stop};
            return true;
        }
        const requested = request;
        if (!requested || requested.ticket !== ticket)
            return false;
        requested.cancel();
        const target = activeEditable();
        return target === requested.target && target.ownerDocument.execCommand('insertText', false, value);
    };
})();
'''


class Browser:
    def __init__(self, mobile=False, mapped=False, sandboxed=True):
        self.mobile = mobile
        self.mapped = mapped
        self.sandboxed = sandboxed
        self.socket = socket.socket(fileno=0)
        self.frames = mmap.mmap(5, 0)
        self.slot_size = len(self.frames) // 2
        if self.slot_size < WIDTH * HEIGHT * 4:
            raise ValueError('Page frame buffer is too small')
        self.viewport = None
        self.free = {0, 1}
        self.visible = True
        self.damaged = False
        self.timer = 0
        self.snapshot_pending = False
        self.tabs = {}
        self.current = None
        self.fullscreen_view = None
        self.revision = None
        self.pending_window = None
        self.next_tab_view = None
        self.touch = None
        self.mouse_pressed = False
        self.page_focused = False
        self.focused_view = None
        self.paste_request = None
        self.clipboard_script = None
        if mobile:
            # Keep one named world alive between target capture and insertion.
            self.clipboard_script = Web.UserScript.new_for_world(
                CLIPBOARD_SCRIPT, Web.UserContentInjectedFrames.TOP_FRAME,
                Web.UserScriptInjectionTime.START, CLIPBOARD_WORLD, None, None,
            )
        self.desktop = False
        self.keep = True
        self.cache = private_directory(Path(GLib.get_user_cache_dir())/'mainline-shell/browser')
        self.profile = private_directory(Path(GLib.get_user_data_dir())/'mainline-shell/browser')
        self.data = Web.WebsiteDataManager(base_data_directory=str(self.profile), base_cache_directory=str(self.cache))
        self.context = Web.WebContext.new_with_website_data_manager(self.data)
        # Off only in the Android preview's PRoot guest (browser_policy.sandbox_impossible).
        self.context.set_sandbox_enabled(self.sandboxed)
        self.context.get_cookie_manager().set_persistent_storage(str(self.profile/'cookies.sqlite'), Web.CookiePersistentStorage.SQLITE)
        self.downloads = Downloads(self.send)
        # The start page's most visited sites: the user's own finished loads.
        self.history = History(self.profile)
        self.visited = {}
        self.failed = set()
        self.context.connect('download-started', self.downloads.start)
        self.window = Gtk.Window() if self.mapped else Gtk.OffscreenWindow()
        if self.mapped:
            self.window.set_decorated(False)
            self.window.set_default_size(360, 540)
        else:
            self.window.set_default_size(WIDTH, HEIGHT)
        self.stack = Gtk.Stack()
        self.stack.set_transition_type(Gtk.StackTransitionType.NONE)
        self.stack.connect('size-allocate', lambda *_: self.damage())
        self.window.add(self.stack)
        self.window.show_all()
        if self.mapped:
            self.window.get_frame_clock().connect('after-paint', lambda *_: self.damage())
        else:
            self.window.connect('damage-event', lambda *_: self.damage() or False)
        GLib.io_add_watch(self.socket.fileno(), GLib.PRIORITY_DEFAULT, GLib.IO_IN | GLib.IO_HUP, self.read)

    def send(self, message):
        try:
            self.socket.send(message.encode()[:2080])
        except OSError:
            Gtk.main_quit()

    def damage(self):
        self.damaged = True
        self.schedule()

    def schedule(self):
        if self.visible and self.current and self.free and self.damaged and not self.timer and not self.snapshot_pending:
            _, width, height = self.viewport or (0, 0, 0)
            interval = max(32, 32 * width * height // (2560 * 1440))
            self.timer = GLib.timeout_add(interval, self.capture)

    @staticmethod
    def allocated(view, viewport):
        return (not viewport or (view.get_allocated_width(), view.get_allocated_height()) == viewport[1:])

    def capture(self):
        self.timer = 0
        view = self.current
        if not view or not self.visible or not self.free:
            return False
        if not self.allocated(view, self.viewport):
            return False
        self.damaged = False
        if self.mapped and self.fullscreen_view == view and self.viewport and view.get_mapped():
            # A WebKit document snapshot can omit an accelerated fullscreen
            # video. Paint this owned Gtk widget's composited backing store.
            generation, width, height = self.viewport
            slot, target = self.frame_slot(width, height)
            try:
                clear = cairo.Context(target)
                clear.set_operator(cairo.OPERATOR_CLEAR)
                clear.paint()
                view.draw(cairo.Context(target))
            except (cairo.Error, GLib.Error):
                # The document snapshot remains usable on engines that cannot
                # paint an accelerated backing store through GTK.
                pass
            else:
                self.send_frame(slot, target, generation)
                self.schedule()
                return False
        self.snapshot_pending = True
        view.get_snapshot(Web.SnapshotRegion.VISIBLE, Web.SnapshotOptions.NONE, None, self.captured, self.viewport)
        return False

    def captured(self, view, result, viewport):
        self.snapshot_pending = False
        try:
            image = view.get_snapshot_finish(result)
            if (view == self.current and self.visible and viewport == self.viewport and self.allocated(view, viewport)
                    and image.get_width() > 0 and image.get_height() > 0):
                generation, width, height = viewport or (0, WIDTH, HEIGHT)
                slot, target = self.frame_slot(width, height)
                paint = cairo.Context(target)
                paint.set_operator(cairo.OPERATOR_SOURCE)
                paint.scale(width / image.get_width(), height / image.get_height())
                paint.set_source_surface(image)
                paint.paint()
                self.send_frame(slot, target, generation)
        except GLib.Error as error:
            self.send('S' + error.message)
        self.schedule()

    def frame_slot(self, width, height):
        slot = next(iter(self.free))
        offset = slot * self.slot_size
        data = memoryview(self.frames)[offset:offset + width * height * 4]
        return slot, cairo.ImageSurface.create_for_data(data, cairo.FORMAT_ARGB32, width, height)

    def send_frame(self, slot, target, generation):
        target.flush()
        self.free.remove(slot)
        suffix = f':{generation}' if generation else ''
        self.send(f'F{slot}:{target.get_width()}x{target.get_height()}{suffix}')

    def state(self, view, *_):
        if view == self.current:
            self.send('U' + (view.get_uri() or 'about:blank'))
            self.send('W' + (view.get_title() or ''))
            self.send('H%d%d' % (view.can_go_back(), view.can_go_forward()))
            self.send('L%d' % view.is_loading())
            self.damage()

    def configure(self, view):
        acceleration = Web.HardwareAccelerationPolicy.ALWAYS if self.mapped else Web.HardwareAccelerationPolicy.NEVER
        view.get_settings().set_hardware_acceleration_policy(acceleration)
        self.set_zoom(view)
        view.connect('notify::title', self.state)
        view.connect('load-changed', self.state)
        view.connect('load-failed', self.load_failed)
        view.connect('load-changed', self.record_visit)
        view.connect('notify::uri', self.state)
        if self.mobile:
            view.get_user_content_manager().add_script(self.clipboard_script)
            view.get_back_forward_list().connect('changed', lambda *_: self.state(view))
            view.connect('enter-fullscreen', self.enter_fullscreen)
            view.connect('leave-fullscreen', self.leave_fullscreen)
        view.connect('decide-policy', self.policy)
        view.connect('permission-request', lambda _v, req: (req.deny(), True)[1])
        view.connect('web-process-terminated', lambda *_: self.send('SPage process stopped. Reload the page.'))
        view.connect('create', self.create_window)

    def load_failed(self, view, *_):
        self.failed.add(view)
        return False

    def count_visit(self, view):
        address_now = view.get_uri()
        if self.history.visit(address_now, self.visited.get(view)):
            self.visited[view] = address_now

    def record_visit(self, view, event):
        if event == Web.LoadEvent.STARTED:
            self.failed.discard(view)
        elif event == Web.LoadEvent.FINISHED:
            # A page that did not load was not visited. A window a page opened
            # is counted when the user's tab takes it (select), not before.
            if view in self.failed:
                self.failed.discard(view)
            elif view in self.tabs.values():
                self.count_visit(view)

    def enter_fullscreen(self, view):
        if view == self.current and self.visible:
            self.fullscreen_view = view
            self.send('VN')
            if self.mapped:
                # The first capture can be scheduled even for an idle page.
                # A subsequent size allocation requests the new viewport frame.
                view.queue_draw()
                self.damage()
        else:
            self.exit_fullscreen(view)
        return True

    def leave_fullscreen(self, view):
        if view == self.fullscreen_view:
            self.fullscreen_view = None
            self.send('V0')
            if self.mapped:
                view.queue_draw()
                self.damage()
        return True

    @staticmethod
    def exit_fullscreen(view):
        view.evaluate_javascript(
            'if (document.fullscreenElement) document.exitFullscreen()',
            -1, 'mainline-browser', None, None, None, None,
        )

    def create_window(self, opener, action):
        if opener != self.current or not self.visible or not action.is_user_gesture():
            return None
        if len(self.tabs) >= MAX_TABS:
            self.send('SClose a tab first: 12 is the most.')
            return None
        if self.pending_window is not None or self.next_tab_view is not None:
            return None
        # Keep WebKit's original navigation, including the request method and
        # opener relationship. The C tab switcher assigns every tab its ID.
        child = Web.WebView.new_with_related_view(opener)
        self.configure(child)
        self.pending_window = child
        child.connect('ready-to-show', lambda _view, revision: self.send('Q' + revision), self.revision)
        return child

    def select(self, text):
        revision, ident, fallback = text.split(' ', 2)
        if not (revision.isdecimal() and ident.isdecimal()):
            raise ValueError('Invalid tab')
        if ident not in self.tabs:
            if len(self.tabs) >= MAX_TABS:
                raise ValueError('Close a tab first')
            view = self.next_tab_view
            self.next_tab_view = None
            adopted = view is not None
            if view is None:
                view = Web.WebView.new_with_context(self.context)
                self.configure(view)
            self.stack.add_named(view, ident)
            self.tabs[ident] = view
            view.show()
            if adopted and not view.is_loading() and view not in self.failed:
                self.count_visit(view)  # its page finished before the tab existed
            if fallback:
                view.load_uri(address(fallback))
        self.revision = revision
        self.current = self.tabs[ident]
        leaving_fullscreen = self.fullscreen_view and self.current != self.fullscreen_view
        if leaving_fullscreen:
            self.exit_fullscreen(self.fullscreen_view)
            self.fullscreen_view = None
        self.stack.set_visible_child(self.current)
        self.current.grab_focus()
        self.touch = None
        self.mouse_pressed = False
        self.apply_focus()
        self.send('I' + revision)
        if leaving_fullscreen:
            self.send('V0')
        self.state(self.current)

    def policy(self, view, decision, kind):
        if kind in (Web.PolicyDecisionType.NAVIGATION_ACTION, Web.PolicyDecisionType.NEW_WINDOW_ACTION):
            uri = decision.get_navigation_action().get_request().get_uri()
            if uri != 'about:blank' and urlsplit(uri).scheme not in ('http', 'https'):
                decision.ignore()
                self.send('SThis address cannot be opened here')
                return True
        if kind == Web.PolicyDecisionType.RESPONSE and not decision.is_mime_type_supported():
            decision.download()
            return True
        return False

    def set_zoom(self, view):
        if self.viewport:
            zoom = min(1.0, self.viewport[1] / 980) if self.mobile and self.desktop else 1.0
        else:
            zoom = WIDTH / 980 if self.desktop else SCALE
        view.set_zoom_level(zoom)

    def set_viewport(self, text):
        generation, width, height = map(int, text.split())
        if (not 0 < generation <= 0xffffffff or not 1 <= width <= MAX_VIEWPORT_EDGE
                or not 1 <= height <= MAX_VIEWPORT_EDGE or width * height > MAX_VIEWPORT_PIXELS
                or width * height * 4 > self.slot_size):
            raise ValueError('Invalid browser viewport')
        before = self.viewport
        self.viewport = generation, width, height
        if before is None or self.mobile and self.desktop and before[1] != width:
            for view in self.tabs.values():
                self.set_zoom(view)
        self.touch = None
        self.mouse_pressed = False
        if self.mapped:
            self.window.resize(width, height)
        else:
            # Offscreen windows allocate their child's requisition and ignore
            # normal Gtk.Window.resize() requests.
            self.window.set_default_size(width, height)
            self.stack.set_size_request(width, height)
            self.window.queue_resize()
        self.damage()

    def apply_focus(self):
        desired = self.current if self.viewport and self.visible and self.page_focused else None
        if desired == self.focused_view:
            return
        self.paste_request = None
        # Offscreen windows never receive seat focus from the compositor.
        # Project the real Shell window's keyboard focus onto its WebView.
        for view, focused in ((self.focused_view, False), (desired, True)):
            if view is None or view.get_window() is None:
                continue
            if focused:
                view.grab_focus()
            event = Gdk.Event.new(Gdk.EventType.FOCUS_CHANGE)
            event.focus_change.window = view.get_window()
            event.focus_change.in_ = focused
            view.send_focus_change(event)
        self.focused_view = desired

    def pointer(self, event_type, x, y, delta=0):
        v = self.current
        event = Gdk.Event.new(event_type)
        scrolling = event_type == Gdk.EventType.SCROLL
        motion = event_type == Gdk.EventType.MOTION_NOTIFY
        fields = event.scroll if scrolling else event.motion if motion else event.button
        fields.window = v.get_window()
        fields.device = v.get_display().get_default_seat().get_pointer()
        fields.time = Gdk.CURRENT_TIME
        scale = 1 if self.viewport else SCALE
        fields.x, fields.y = x * scale, y * scale
        if self.viewport:
            fields.x_root, fields.y_root = fields.x, fields.y
            fields.time = (GLib.get_monotonic_time() // 1000) & 0xffffffff
        if scrolling:
            fields.direction = Gdk.ScrollDirection.SMOOTH
            fields.delta_x, fields.delta_y = 0., delta/35.
        elif motion:
            fields.state = Gdk.ModifierType.BUTTON1_MASK if self.mouse_pressed else 0
        else:
            fields.button = 1
            fields.state = 0 if event_type == Gdk.EventType.BUTTON_PRESS else Gdk.ModifierType.BUTTON1_MASK
        v.event(event)
        if not motion:
            self.damage()

    def paste_text(self, view, text, commit):
        ticket, _, value = text.partition(' ')
        if not (ticket.isascii() and ticket.isdecimal() and len(ticket) <= 10):
            return
        if not self.mobile or not self.visible or view is not self.focused_view:
            self.paste_request = None
            return
        request = (view, self.revision, ticket)
        if commit:
            if self.paste_request != request or not value or len(value.encode()) > CLIPBOARD_LIMIT:
                return
            self.paste_request = None
        else:
            self.paste_request = request
        # Run the target check and plaintext edit together in the web process.
        # Passing the text as an argument keeps it out of JavaScript source.
        arguments = GLib.Variant('a{sv}', {
            'ticket': GLib.Variant('s', ticket), 'commit': GLib.Variant('s', '1' if commit else ''),
            'value': GLib.Variant('s', value),
        })
        view.call_async_javascript_function(
            'return globalThis.mainlinePaste?.(ticket, commit, value)',
            -1, arguments, CLIPBOARD_WORLD, None, None, None, None,
        )

    def command(self, packet):
        op, text = packet[:1], packet[1:]
        v = self.current
        if op == 'A' and text in ('0','1'):
            self.free.add(int(text))
            self.schedule()
        elif op == 'V':
            self.visible = text == '1'
            self.apply_focus()
            if self.visible:
                self.damage()
        elif op == 'q' and self.pending_window is not None:
            if text == '1':
                # The next packet selects the new native card.
                self.next_tab_view = self.pending_window
            else:
                self.pending_window.destroy()
            self.pending_window = None
        elif op == 'I':
            self.select(text)
        elif op == 'L':
            Gtk.Settings.get_default().set_property('gtk-application-prefer-dark-theme', text == '1')
            self.damage()
        elif op == 'Y':
            self.desktop = text == '1'
            for view in self.tabs.values():
                self.set_zoom(view)
            self.damage()
        elif op == 'v':
            self.set_viewport(text)
        elif op == 'k' and text in ('0', '1'):
            self.page_focused = text == '1'
            self.apply_focus()
        elif op == 'C':
            self.history.clear()
            self.visited.clear()
            self.data.clear(Web.WebsiteDataTypes.ALL, 0, None, lambda d, r: (d.clear_finish(r), self.send('SBrowsing data cleared')))
        elif not v:
            return
        elif op == 'N':
            v.load_uri(address(text))
        elif op == 'Z':
            v.load_uri('about:blank')
        elif op == 'B' and v.can_go_back():
            v.go_back()
        elif op == 'G' and not text and v.can_go_forward():
            v.go_forward()
        elif op == 'R':
            v.reload()
        elif op == 'F' and text == '0' and self.fullscreen_view:
            self.exit_fullscreen(self.fullscreen_view)
        elif op == 'O':
            closed = [text] if text else [k for k, view in self.tabs.items() if view != v]
            for ident in closed:
                if ident in self.tabs and self.tabs[ident] != v:
                    gone = self.tabs.pop(ident)
                    self.visited.pop(gone, None)
                    self.failed.discard(gone)
                    gone.destroy()
        elif op in ('p', 'P'):
            self.paste_text(v, text, op == 'P')
        elif op == 'T':
            v.execute_editing_command_with_argument('InsertText', text)
        elif op == 'K' and text in ('Enter','Backspace'):
            for kind in (Gdk.EventType.KEY_PRESS, Gdk.EventType.KEY_RELEASE):
                e = Gdk.Event.new(kind)
                e.key.window = v.get_window()
                e.key.device = v.get_display().get_default_seat().get_keyboard()
                e.key.keyval = Gdk.KEY_Return if text == 'Enter' else Gdk.KEY_BackSpace
                e.key.time = Gdk.CURRENT_TIME
                v.event(e)
        elif op == 'W':
            x,y,dy = map(int,text.split())
            self.pointer(Gdk.EventType.SCROLL,x,y,dy)
        elif op in ('b', 'm', 'e') and self.viewport:
            x, y = map(int, text.split())
            if not (0 <= x < self.viewport[1] and 0 <= y < self.viewport[2]):
                return
            if op == 'b':
                self.page_focused = True
                self.apply_focus()
                self.pointer(Gdk.EventType.BUTTON_PRESS, x, y)
                self.mouse_pressed = True
            elif op == 'm':
                self.pointer(Gdk.EventType.MOTION_NOTIFY, x, y)
            elif self.mouse_pressed:
                self.pointer(Gdk.EventType.BUTTON_RELEASE, x, y)
                self.mouse_pressed = False
        elif op == 'D':
            if self.viewport:
                self.page_focused = True
                self.apply_focus()
            x,y = map(int,text.split())
            self.touch = (x,y,y,False)
        elif op == 'M' and self.touch:
            x,y = map(int,text.split())
            x0,y0,old_y,moved = self.touch
            moved |= abs(y-y0)>5 or abs(x-x0)>5
            if moved:
                self.pointer(Gdk.EventType.SCROLL,x,y,old_y-y)
            self.touch = (x0,y0,y,moved)
        elif op == 'E' and self.touch:
            x,y,_,moved = self.touch
            if not moved:
                self.pointer(Gdk.EventType.BUTTON_PRESS,x,y)
                self.pointer(Gdk.EventType.BUTTON_RELEASE,x,y)
            self.touch = None
        elif op == 'X':
            self.touch = None
            self.mouse_pressed = False

    def read(self, _fd, _flags):
        try:
            packet = self.socket.recv(CLIPBOARD_LIMIT + 32)
            if not packet:
                Gtk.main_quit()
                return False
            self.command(packet.decode())
        except (ValueError, GLib.Error) as error:
            self.send('S' + str(error))
        return True


if __name__ == '__main__':
    os.umask(0o077)
    if os.geteuid() == 0:
        sys.exit('Run the browser in a user session')
    sandbox = sandbox_policy()
    if sandbox == 'denied':
        # The renderer uses this exit status even when WebKit cannot start a child.
        sys.exit(78)
    mobile = "--mobile" in sys.argv[1:]
    with mapped_display(mapped_mobile_session(mobile)) as mapped:
        # Importing Gtk initializes its display. Choose the transport first.
        import cairo
        import gi

        gi.require_version('Gtk', '3.0')
        gi.require_version('Gdk', '3.0')
        gi.require_version('WebKit2', '4.1')
        from gi.repository import Gdk, GLib, Gtk, WebKit2 as Web

        browser = Browser(mobile=mobile, mapped=mapped, sandboxed=sandbox == 'sandboxed')
        if sandbox != 'sandboxed':
            browser.send('SSite isolation is off in the Android preview')
        try:
            Gtk.main()
        finally:
            browser.downloads.close()
            browser.window.destroy()
