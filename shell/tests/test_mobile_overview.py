#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check the mobile Windows carousel: hitboxes, reflow, gestures and keys against native Wayland windows."""
import argparse
import errno
from contextlib import ExitStack, closing
from io import BytesIO
import json
import os
from pathlib import Path
import re
import shlex
import signal
from statistics import median, quantiles
import subprocess
import time

from PIL import Image

from private_bus import start_private_test
from test_desktop_overview_preview import color_bounds
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


PREVIEW_PAINTER = r"""
#include <gtk/gtk.h>
#include <gdk/gdkwayland.h>
#include <glib-unix.h>
#include <string.h>
#include <wayland-client.h>
#include "overview.h"

static struct mainline_preview_privacy_v1 *privacy;
static struct wl_surface *surface;
static GtkWidget *canvas;
static const char *colors[2];
static unsigned phase;
static gboolean hidden;

static void global(void *data, struct wl_registry *registry, uint32_t name,
                   const char *interface, uint32_t version) {
    g_assert_cmpstr(interface, !=, "mainline_overview_v1");
    if (!strcmp(interface, "mainline_preview_privacy_v1"))
        privacy = wl_registry_bind(registry, name, &mainline_preview_privacy_v1_interface, 1);
}
static void removed(void *data, struct wl_registry *registry, uint32_t name) {}
static const struct wl_registry_listener registry_listener = {.global = global, .global_remove = removed};

static gboolean repaint(gpointer data) {
    phase = 1 - phase;
    gtk_widget_queue_draw(canvas);
    return G_SOURCE_CONTINUE;
}
static gboolean toggle_privacy(gpointer data) {
    hidden = !hidden;
    mainline_preview_privacy_v1_set_hidden(privacy, surface, hidden);
    gdk_display_flush(gdk_display_get_default());
    return G_SOURCE_CONTINUE;
}
static gboolean draw(GtkWidget *widget, cairo_t *cr, gpointer data) {
    GdkRGBA color;
    g_assert(gdk_rgba_parse(&color, colors[phase]));
    gdk_cairo_set_source_rgba(cr, &color);
    cairo_paint(cr);
    return FALSE;
}
int main(int argc, char **argv) {
    g_assert_cmpint(argc, ==, 4);
    colors[0] = argv[2];
    colors[1] = argv[3];
    gtk_init(&argc, &argv);
    GdkDisplay *display = gdk_display_get_default();
    struct wl_display *wayland = gdk_wayland_display_get_wl_display(display);
    struct wl_registry *registry = wl_display_get_registry(wayland);
    wl_registry_add_listener(registry, &registry_listener, NULL);
    g_assert_cmpint(wl_display_roundtrip(wayland), >=, 0);
    g_assert_nonnull(privacy);

    GtkWidget *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), argv[1]);
    gtk_window_set_decorated(GTK_WINDOW(window), FALSE);
    gtk_window_set_default_size(GTK_WINDOW(window), 240, 460);
    canvas = gtk_drawing_area_new();
    gtk_container_add(GTK_CONTAINER(window), canvas);
    g_signal_connect(canvas, "draw", G_CALLBACK(draw), NULL);
    g_signal_connect(window, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    gtk_widget_realize(window);
    surface = gdk_wayland_window_get_wl_surface(gtk_widget_get_window(window));
    g_assert_nonnull(surface);
    g_unix_signal_add(SIGUSR1, repaint, NULL);
    g_unix_signal_add(SIGUSR2, toggle_privacy, NULL);
    gtk_widget_show_all(window);
    gtk_main();
    return 0;
}
"""


def build_preview_painter(path):
    repo = Path(__file__).resolve().parents[2]
    protocols = ((repo / "compositor/mainline-overview-v1.xml", "overview"),
                 (repo / "ui/wayland-protocols/wlr-foreign-toplevel-management-unstable-v1.xml", "foreign"))
    for xml, name in protocols:
        for mode, suffix in (("client-header", ".h"), ("private-code", ".c")):
            subprocess.run(["wayland-scanner", mode, xml, path / (name + suffix)], check=True)
    flags = shlex.split(subprocess.check_output(
        ["pkg-config", "--cflags", "--libs", "gtk+-3.0", "wayland-client"], text=True))
    source, binary = path / "preview-painter.c", path / "preview-painter"
    source.write_text(PREVIEW_PAINTER)
    subprocess.run(["cc", source, path / "overview.c", path / "foreign.c", "-o", binary, *flags], check=True)
    return binary


def exercise(stage, artifacts, gpu, ukrainian, preview_content, drm_device, animated, touch_compositor=None):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell/settings.json"
    settings.parent.mkdir(parents=True)
    settings.write_text(json.dumps({"theme": "daylight", "language": int(ukrainian), "effects": 2,
                                    "animation": 2 if animated else 5, "glass_motion": False}) + "\n")
    labels = ("Домівка", "Вікна", "Активувати", "Закрити", "Вікон: {}", "Немає відкритих вікон", "Очистити все",
              "Програми") \
        if ukrainian else ("Home", "Windows", "Focus", "Close", "Windows: {}", "No application windows", "Clear all",
                           "Apps")
    home_label, windows_label, focus_label, close_label, count_label, empty_label, clear_label, apps_label = labels
    nav_home_label = "Дім" if ukrainian else home_label
    catalog_label = "Програми" if ukrainian else "Applications"
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_HELPER=str(lib / "desktop.py"),
               MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if gpu else "0", MAINLINE_SHELL_PROFILE="1",
               MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_SESSION_PROFILE="mobile", XKB_DEFAULT_LAYOUT="us",
               WLR_HEADLESS_OUTPUTS="1", LC_ALL="C.UTF-8", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    if drm_device:
        env.update(WLR_RENDERER="gles2", WLR_RENDER_DRM_DEVICE=str(drm_device))
    if gpu:
        env["MAINLINE_MATERIAL_TRACE"] = str(artifacts / "material.log")
    optical_trace = artifacts / "optical-motion.log"
    if gpu and animated:
        env["MAINLINE_ICON_MOTION_TRACE"] = str(optical_trace)

    def run(*command):
        return subprocess.check_output(command, env=env, timeout=6)

    def state():
        return json.loads(run(lib / "mainline-desktop-control", "state"))

    with ExitStack() as stack:
        touch = None
        if touch_compositor:
            fifo = runtime / "overview-touch"
            os.mkfifo(fifo)
            env["MAINLINE_TEST_ROTATION_TOUCH_FIFO"] = str(fifo)
        server = stack.enter_context(process([touch_compositor or lib / "mainline-compositor", "--headless-test"],
                                             env, artifacts / "compositor.log"))
        if touch_compositor:
            def connect_touch():
                try:
                    return os.open(fifo, os.O_WRONLY | os.O_NONBLOCK)
                except OSError as error:
                    if error.errno != errno.ENXIO:
                        raise
                    return None

            descriptor = wait_for(connect_touch, "native test touchscreen", server)
            touch = stack.enter_context(os.fdopen(descriptor, "w", buffering=1))

        def touch_path(*points, hold=0):
            for index, (x, y) in enumerate(points):
                action = "motion" if index else "down"
                print(f"{action} {x / 360:.8f} {y / 800:.8f}", file=touch)
                time.sleep(.025)
                if not index and hold:
                    time.sleep(hold)
            print("up", file=touch)

        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*")
                                                       if p.is_socket()), None), "private Wayland display", server)
        def resize(mode, transform, size):
            run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", f"{mode}@60Hz", "--scale", "2",
                "--transform", transform)
            output, = state()["outputs"]
            rect = output["rect"]
            assert (rect["width"], rect["height"], output["scale"]) == (*size, 2), output

        resize("720x1600", "normal", (360, 800))
        trace = artifacts / "shell.log"
        shell = stack.enter_context(process([stage / "bin/mainline-shell", "--shell"], env, trace))
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert keyboard.stdout.readline().strip() == "ready"
        Atspi.init()

        def named(parent, name):
            if parent is None:
                return None
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                parent.clear_cache()
                return next((child for index in range(parent.get_child_count())
                             if (child := parent.get_child_at_index(index)) and child.get_name() == name), None)
            except GLib.Error:
                return None

        app = wait_for(lambda: named(Atspi.get_desktop(0), "Mainline Shell"), "application accessibility", shell)

        def page(name):
            return wait_for(lambda: named(app, name), f"{name} frame", shell)

        def window_button(parent, name):
            return wait_for(lambda: named(parent, name), name, shell)

        def box(button):
            area = button.get_extents(Atspi.CoordType.WINDOW)
            return area.x, area.y, area.width, area.height

        def tap(button, size):
            x, y, w, h = box(button)
            pointer.send(f"move {x + w // 2} {y + h // 2} {size[0]} {size[1]}")
            pointer.send("press")
            pointer.send("release")

        def drag_edge(size, start, end):
            pointer.send(f"move {start} 250 {size[0]} {size[1]}")
            pointer.send("press")
            for step in range(1, 7):
                x = start + (end - start) * step // 6
                pointer.send(f"move {x} 250 {size[0]} {size[1]}")
                time.sleep(.025)
            pointer.send("release")

        def key(code):
            for pressed in (1, 0):
                keyboard.stdin.write(f"k {code} {pressed}\n")
                keyboard.stdin.flush()
                assert keyboard.stdout.readline().strip() == "ok"

        def capture(name, size):
            path = artifacts / f"{name}.png"
            run("grim", path)
            with Image.open(path) as image:
                assert image.size == tuple(v * 2 for v in size), image.size

        def overview():
            shell.send_signal(signal.SIGRTMIN + 1)
            return page(windows_label)

        # The bar is Home, the open applications and Apps: the overview has no key there. Apps' Windows tile
        # opens it for a tap, the keyboard and a screen reader; a swipe up from the bar lifts it (below).
        home = page(home_label)
        assert named(home, windows_label) is None, "the bar offers no Windows key"
        apps_button = window_button(home, apps_label)
        tooltip_label = "Підказка дока" if ukrainian else "Dock tooltip"

        def tooltip_visible():
            tooltip = named(app, tooltip_label)
            return tooltip and tooltip.get_state_set().contains(Atspi.StateType.SHOWING)

        x, y, w, h = box(apps_button)
        pointer.send(f"move {x + w // 2} {y + h // 2} 360 800")
        wait_for(tooltip_visible, "a pointer over the mobile dock opens its tooltip", shell)
        capture("dock-tooltip", (360, 800))
        if gpu and animated:
            def optical_hover():
                return optical_trace.exists() and any(
                    entry[0] == "layers" and float(entry[2]) > .8
                    for line in optical_trace.read_text().splitlines() if len(entry := line.split()) == 7)
            wait_for(optical_hover, "the dock icon responds through the common GPU light", shell)
        pointer.send("move 180 400 360 800")
        wait_for(lambda: not tooltip_visible(), "leaving the dock hides its tooltip", shell)
        tap(apps_button, (360, 800))
        tap(window_button(page(catalog_label), windows_label), (360, 800))
        empty = page(windows_label)
        wait_for(lambda: empty.get_description() == empty_label, "empty overview", shell)
        capture("empty", (360, 800))

        clients = {}
        for index in range(8):
            title = f"Mobile window {index + 1}"
            app_id = f"org.mainline.MobileOverview{index + 1}"
            client = stack.enter_context(process(["foot", "-a", app_id, "-T", title, "sleep", "120"],
                                                 env, artifacts / f"client-{index + 1}.log"))
            live = wait_for(lambda: next((row for row in state()["windows"] if row["app"] == app_id), None),
                            title, client)
            clients[title] = client, live["id"]

        frames = {}

        def cards(frame, size):
            """Every window's card and Close key, and the whole card nearest the middle of the screen."""
            found = {}
            for index in range(1, 9):
                title = f"Mobile window {index}"
                card, close = named(frame, f"{focus_label}: {title}"), named(frame, f"{close_label}: {title}")
                if card is not None and close is not None:
                    found[title] = (box(card), box(close))
            whole = {title: rects for title, rects in found.items()
                     if 0 <= rects[0][0] and rects[0][0] + rects[0][2] <= size[0] and rects[0][2] > 0}
            if not whole:
                return found, None
            middle = min(whole, key=lambda title: abs(whole[title][0][0] + whole[title][0][2] // 2 - size[0] // 2))
            return found, middle

        def wait_middle(frame, size, title, reason):
            def centered():
                found, middle = cards(frame, size)
                if middle != title:
                    return False
                x, _, w, _ = found[title][0]
                return abs(x + w // 2 - size[0] // 2) <= 1
            try:
                return wait_for(centered, reason, shell)
            except RuntimeError as error:
                capture("carousel-settle-failure", size)
                raise RuntimeError(f"{reason}: {cards(frame, size)}") from error

        # The Recovery-style carousel (2026-12-04): the most recent window in the middle, older ones to the left,
        # each card whole on screen when in the middle, with a 48 lp Close key above it; Clear all is 48 lp tall.
        for name, mode, transform, size in (
            ("compact", "640x1120", "normal", (320, 560)),
            ("portrait", "720x1600", "normal", (360, 800)),
            ("landscape-90", "720x1600", "90", (800, 360)),
            ("wide-portrait", "1080x2408", "normal", (540, 1204)),
            ("wide-landscape-270", "1080x2408", "270", (1204, 540)),
            ("portrait-return", "720x1600", "normal", (360, 800)),
        ):
            resize(mode, transform, size)
            frame = overview()
            expected_description = count_label.format(8)
            wait_for(lambda: frame.get_description() == expected_description, expected_description, shell)

            def sample():
                found, middle = cards(frame, size)
                clear = named(frame, clear_label)
                nav = named(frame, nav_home_label)  # the bar's Home key stands under the overview
                if len(found) != 8 or middle is None or clear is None or nav is None:
                    return None
                card, close = found[middle]
                clear_box, nav_box = box(clear), box(nav)
                if nav_box[1] < size[1] - 95 or nav_box[1] >= size[1] or clear_box[3] != 48:
                    return None
                if close[2:] != (48, 48) or close[1] + close[3] > card[1] or close[0] + close[2] > card[0] + card[2]:
                    return None
                # Clear all stands below the cards, or at the top right of a short landscape; never on a card.
                def apart(r, s):
                    return r[0] + r[2] <= s[0] or s[0] + s[2] <= r[0] or r[1] + r[3] <= s[1] or s[1] + s[3] <= r[1]
                if not (apart(clear_box, card) and apart(clear_box, close) and clear_box[1] + 48 <= nav_box[1]):
                    return None
                order = sorted(found, key=lambda title: found[title][0][0])
                return {"middle": middle, "card": card, "close": close, "clear": clear_box, "order": order}

            try:
                measures = wait_for(sample, f"{name} overview carousel", shell)
            except RuntimeError as error:
                capture(f"{name}-timeout", size)
                frame.clear_cache()
                controls = [(child.get_name(), box(child)) for index in range(frame.get_child_count())
                            if (child := frame.get_child_at_index(index))]
                raise RuntimeError(f"{error}. Accessible controls: {controls}") from error
            card = measures["card"]
            assert card[2] >= 144 and card[3] >= 120 and 0 <= card[1] and card[1] + card[3] < size[1] - 80, measures
            frames[name] = {"viewport": size, "transform": transform, **measures}
            capture(name, size)

        frame = page(windows_label)
        order = list(clients)  # real mapping order, including cards whose visible bounds are clipped away
        newest, oldest = order[-1], order[0]
        assert frames["portrait-return"]["middle"] == newest, frames["portrait-return"]
        pointer.send("move 180 400 360 800")
        pointer.send("scroll 10")
        wait_middle(frame, (360, 800), order[-2], "the wheel moves to the next older card")
        capture("scrolled", (360, 800))
        key(102)  # Home: the oldest card, focused
        wait_middle(frame, (360, 800), oldest, "Home shows the oldest card")
        first = window_button(frame, f"{focus_label}: {oldest}")
        wait_for(lambda: first.get_state_set().contains(Atspi.StateType.FOCUSED), "keyboard-visible focus", shell)
        key(28)  # Enter activates only that window.
        _, target = clients[oldest]
        wait_for(lambda: any(w["id"] == target and w["focused"] for w in state()["windows"]),
                 "keyboard activation of the oldest window", shell)

        frame = overview()
        # The activated window kept the keyboard: a touch on the overview's status row returns it to the shell.
        pointer.send("move 180 14 360 800")
        pointer.send("press")
        pointer.send("release")
        time.sleep(.2)
        key(107)  # End: the newest card (the window just activated is now the most recent), focused
        def rightmost():
            found = cards(frame, (360, 800))[0]
            return max(found, key=lambda title: found[title][0][0]) if len(found) == 8 else None
        newest_now = wait_for(lambda: (right := rightmost()) and cards(frame, (360, 800))[1] == right and right,
                              "End shows the newest (rightmost) card in the middle", shell)
        card_now = window_button(frame, f"{focus_label}: {newest_now}")
        wait_for(lambda: card_now.get_state_set().contains(Atspi.StateType.FOCUSED), "End focuses its card", shell)
        key(111)  # Delete closes the focused card's window.
        deleted, deleted_id = clients[newest_now]
        wait_for(lambda: deleted.poll() is not None, "Delete closed the focused window", shell)
        wait_for(lambda: frame.get_description() == count_label.format(7), "live overview count after Delete", shell)

        middle = wait_for(lambda: cards(frame, (360, 800))[1], "a card in the middle", shell)
        tap(window_button(frame, f"{close_label}: {middle}"), (360, 800))
        tapped, tapped_id = clients[middle]
        wait_for(lambda: tapped.poll() is not None, "Close key closed the middle window", shell)
        wait_for(lambda: frame.get_description() == count_label.format(6), "live overview count after Close", shell)
        capture("after-close", (360, 800))

        def swipe(start, end, size=(360, 800)):
            pointer.send(f"move {start[0]} {start[1]} {size[0]} {size[1]}")
            pointer.send("press")
            for step in range(1, 9):
                x = start[0] + (end[0] - start[0]) * step // 8
                y = start[1] + (end[1] - start[1]) * step // 8
                pointer.send(f"move {x} {y} {size[0]} {size[1]}")
                time.sleep(.02)
            pointer.send("release")

        middle = wait_for(lambda: cards(frame, (360, 800))[1], "a card after closing", shell)
        card = cards(frame, (360, 800))[0][middle][0]
        centre = (card[0] + card[2] // 2, card[1] + card[3] // 2)
        swipe(centre, (centre[0] + 120, centre[1]))  # sideways: the older neighbour comes to the middle
        older = wait_for(lambda: (now := cards(frame, (360, 800))[1]) != middle and now, "a sideways swipe", shell)
        wait_middle(frame, (360, 800), older, "the swipe settles on the selected card")
        card = cards(frame, (360, 800))[0][older][0]
        centre = (card[0] + card[2] // 2, card[1] + card[3] // 2)
        swipe(centre, (centre[0], max(60, centre[1] - 260)))  # up: its window closes
        swiped, swiped_id = clients[older]
        wait_for(lambda: swiped.poll() is not None, "a card swiped up closed its window", shell)
        wait_for(lambda: frame.get_description() == count_label.format(5), "live overview count after swipe", shell)
        closed = {deleted_id, tapped_id, swiped_id}
        assert {w["id"] for w in state()["windows"]} == {item[1] for item in clients.values()} - closed
        capture("after-swipe", (360, 800))
        key(1)  # Escape follows the mobile Back route.
        page(home_label)

        # The overview rises out of the navigation under a swipe up; a finger that comes back down sinks it back.
        home = page(home_label)
        key_box = box(window_button(home, apps_label))  # anywhere on the bar: here from its Apps key
        start = (key_box[0] + key_box[2] // 2, key_box[1] + key_box[3] // 2)
        pointer.send(f"move {start[0]} {start[1]} 360 800")
        pointer.send("press")
        for y in (start[1] - 30, start[1] - 90, start[1] - 150, start[1] - 100, start[1] - 40, start[1] - 10):
            pointer.send(f"move {start[0]} {y} 360 800")
            time.sleep(.06)
        pointer.send("release")
        time.sleep(.5)
        assert named(app, home_label) is not None, "a swipe that came back down left Home"
        swipe(start, (start[0], start[1] - 420))
        frame = page(windows_label)
        wait_for(lambda: frame.get_description() == count_label.format(5), "the overview risen by a swipe", shell)
        wait_for(lambda: named(frame, clear_label), "the risen overview's Clear all", shell)
        capture("risen-by-swipe", (360, 800))
        tap(window_button(frame, clear_label), (360, 800))
        wait_for(lambda: frame.get_description() == empty_label, "Clear all closed every window", shell)
        wait_for(lambda: not state()["windows"], "no windows remain", shell)
        capture("cleared", (360, 800))
        key(1)
        page(home_label)

        overview()
        drag_edge((360, 800), 355, 310)
        page(windows_label)
        drag_edge((360, 800), 355, 230)
        page(home_label)
        resize("1080x2408", "270", (1204, 540))
        overview()
        drag_edge((1204, 540), 5, 135)
        page(home_label)
        time.sleep(.15)
        presented = re.findall(r"shell-profile presented frame=(\d+) flags=(\d+) commit_us=(\d+)"
                               r"(?: dispatch_us=(\d+))?[^\n]* present_ns=(\d+) refresh_ns=(\d+)",
                               trace.read_text())
        assert len(presented) > 5, "native compositor did not send presentation feedback"
        times = [int(entry[4]) for entry in presented]
        assert all(previous <= current for previous, current in zip(times, times[1:])), times
        commits = [int(entry[2]) for entry in presented]
        dispatches = [int(entry[3]) for entry in presented if entry[3]]
        assert dispatches, "no presentation feedback was linked to overview input"
        preview = {}
        if preview_content:
            resize("720x1600", "normal", (360, 800))
            painter = build_preview_painter(runtime)
            painter_env = dict(env, GDK_BACKEND="wayland")
            neighbor_color, center_color, repaint_color = ("#ef133f", "#08eb91", "#d71de8")
            titles = ("Older live window", "Newest live window")
            clients = []
            for title, initial in zip(titles, (neighbor_color, center_color)):
                clients.append(stack.enter_context(process([painter, title, initial, repaint_color],
                    painter_env, artifacts / f"{title.split()[0].lower()}-preview.log")))
                wait_for(lambda: any(w["title"] == title and w["focused"] for w in state()["windows"]),
                         f"{title} focused", clients[-1])

            if touch:
                # The last 12 lp also arm the system bottom gesture.
                touch_path((180, 794), (180, 721), (180, 688), (180, 627), (180, 565),
                           (180, 514), (180, 430), (180, 378), hold=.3)
                frame = page(windows_label)
            else:
                frame = overview()
            wait_for(lambda: frame.get_description() == count_label.format(2), "two live preview cards", shell)
            window_button(frame, f"{focus_label}: {titles[-1]}")

            def preview_frame(name, color, *, absent=(), expected=None):
                def check():
                    with Image.open(BytesIO(run("grim", "-"))) as shot:
                        image = shot.convert("RGB")
                    bounds = color_bounds(image, color)
                    if (bounds and (expected is None or bounds == expected)
                            and all(not color_bounds(image, stale) for stale in absent)):
                        image.save(artifacts / f"{name}.png")
                        return bounds
                return wait_for(check, name, server, timeout=8)

            preview["center"] = preview_frame("overview-live", center_color)
            x1, y1, x2, y2 = preview["center"]
            assert 120 < x1 < 360 < x2 < 600 and 180 < y1 < y2 < 1380, preview
            preview["neighbor"] = preview_frame("overview-neighbor", neighbor_color)
            assert preview["neighbor"][0] == 0 and preview["neighbor"][2] < x1, preview
            clients[-1].send_signal(signal.SIGUSR1)
            preview["repainted"] = preview_frame("overview-repainted", repaint_color, absent=(center_color,))
            assert preview["repainted"] == preview["center"], preview
            clients[-1].send_signal(signal.SIGUSR2)
            preview_frame("overview-protected", neighbor_color, absent=(center_color, repaint_color))
            clients[-1].send_signal(signal.SIGUSR2)
            assert preview_frame("overview-after-opt-in", repaint_color) == preview["center"]
            if touch:
                touch_path((180, 440), (204, 440), (228, 440), (254, 440), (282, 440), (314, 440))
                preview["first_touch_after_bottom_reveal"] = preview_frame(
                    "overview-first-touch-after-bottom-reveal", neighbor_color, expected=preview["center"])
            with process([lib / "mainline-shell", "--wayland", "--lock"], dict(env, WAYLAND_DEBUG="client"),
                         artifacts / "locker.log") as locker:
                wait_for(lambda: ".locked()" in (artifacts / "locker.log").read_text(),
                         "ext-session-lock acknowledgement", locker)
                capture("overview-locked", (360, 800))
                with Image.open(artifacts / "overview-locked.png") as shot:
                    image = shot.convert("RGB")
                    assert all(not color_bounds(image, color) for color in (neighbor_color, center_color, repaint_color))
            preview["opt_out_and_lock_hide_content"] = True
        return {"views": frames, "scale": 2, "language": "uk" if ukrainian else "en", "live_previews": preview,
                "dock_hover_tooltip": True, "animation_enabled": animated,
                "focused_window": target, "closed_windows": sorted(closed),
                "presentation": {"samples": len(presented), "flags": sorted({int(entry[1]) for entry in presented}),
                                 "refresh_ns": sorted({int(entry[5]) for entry in presented}),
                                 "commit_median_us": median(commits), "commit_p95_us": quantiles(commits, n=20)[18],
                                 "input_samples": len(dispatches), "input_median_us": median(dispatches)},
                "actions": ["open from Home", "native carousel", "wheel to the older card", "Home/End focus",
                            "Enter activation", "Delete closes", "Close key", "sideways swipe", "swipe up closes",
                            "Clear all", "Escape to Home", "edge drag cancels below threshold", "edge Back on both sides"]}


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--gpu", action="store_true", help="start the staged glass helper")
    parser.add_argument("--ukrainian", action="store_true", help="exercise longer localized actions")
    parser.add_argument("--preview-content", action="store_true", help="measure native client pixels and preview privacy")
    parser.add_argument("--drm-device", type=Path, help="use GLES on this render node")
    parser.add_argument("--animated", action="store_true", help="use native gesture settling with inherited velocity")
    parser.add_argument("--touch-compositor", type=Path, help="use the mobile-rotation-touch test compositor")
    args = parser.parse_args()
    if args.touch_compositor and not args.preview_content:
        parser.error("--touch-compositor requires --preview-content")
    args.artifacts.mkdir(parents=True, exist_ok=True)
    receipt = exercise(args.stage.resolve(), args.artifacts.resolve(), args.gpu, args.ukrainian, args.preview_content,
                       args.drm_device, args.animated, args.touch_compositor)
    (args.artifacts / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps(receipt))
