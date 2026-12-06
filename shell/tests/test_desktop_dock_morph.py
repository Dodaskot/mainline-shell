#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive the real per-output renderer's dock gesture over the private Wayland seat."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import subprocess
import sys
import time

from PIL import Image, ImageChops
from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import ROOT, VirtualPointer, wait_for

OUTPUT = "HEADLESS-1"
APPS = "Apps"


def exercise(out, compositor, control):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True)
    profile = {"dock_mode": "gesture", "motion_ms": 380, "hold_ms": 400, "px_per_mm": 4,
               "dock_mm": 10, "overview_mm": 24}
    preferences = config / "settings.json"
    preferences.write_text('{"theme":"graphite","language":0,"animation":3,"effects":1}')
    fixtures = [f"org.mainline.DockOverflow{i:02d}" for i in range(16)]
    apps = Path(os.environ["XDG_DATA_HOME"]) / "applications"
    apps.mkdir(parents=True, exist_ok=True)
    for app in fixtures:
        (apps / (app + ".desktop")).write_text(
            f"[Desktop Entry]\nType=Application\nName={app}\nExec=foot -a {app}\n")
    pinned = ["files", "browser", "terminal", "player", "settings"]

    def save_profile(**changes):
        profile.update(changes)
        temp = config / "desktop.tmp"
        temp.write_text(json.dumps({"panel_defaults": profile, "pins": pinned}))
        temp.replace(config / "desktop.json")
    save_profile()

    lib = control.parent
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", WLR_HEADLESS_OUTPUTS="1",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    def run(*argv):
        return subprocess.check_output(argv, env=env, timeout=6)
    run("gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
        "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>")
    Atspi.init()
    desktop = Atspi.get_desktop(0)
    def children(node):
        node.clear_cache()
        return [n for i in range(node.get_child_count()) if (n := node.get_child_at_index(i))]
    def frames():
        while GLib.MainContext.default().iteration(False):
            pass
        try:
            result = []
            for app in children(desktop):
                if app.get_name() != f"Mainline Shell panel — {OUTPUT}":
                    continue
                for frame in children(app):
                    extent = frame.get_extents(Atspi.CoordType.WINDOW)
                    buttons = {b.get_name(): b for b in children(frame)}
                    result.append((frame.get_name(), extent.width, extent.height, buttons))
            return result
        except GLib.Error:
            return []
    def handle():
        return next((row for row in frames() if "Open dock" in row[3] and row[1] == 144), None)
    def dock():
        return next((row for row in frames() if "Windows (Super+Tab)" in row[3]), None)
    def click(name):
        for _, _, _, buttons in frames():
            if name in buttons:
                return buttons[name].get_action_iface().do_action(0)
        return False
    def state():
        return json.loads(run(control, "state"))
    def shot(name):
        path = out / (name + ".png")
        run("grim", "-s", "1", "-o", OUTPUT, path)
        with Image.open(path) as img:
            return img.convert("RGB")
    def visible_dock():
        row = dock()
        return row if row and row[2] == 84 else None

    with ExitStack() as stack:
        server = stack.enter_context(process([compositor, "--headless-test"], env, out / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                                          "private Wayland display", server)
        def mode(w,h):
            run("wlr-randr", "--output", OUTPUT, "--custom-mode", f"{w}x{h}@60Hz")
        mode(1280,720)
        chrome = stack.enter_context(process([sys.executable, "-B", lib / "desktop_chrome.py"], env, out / "chrome.log"))
        until = lambda predicate, title: wait_for(predicate, title, chrome)
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        move = lambda x,y: pointer.send(f"move {x} {y} 1280 720")
        def press():
            move(640,708)
            pointer.send("press")
        def dismiss():
            move(25,380)
            pointer.send("press")
            pointer.send("release")
            until(lambda: not dock(), "outside press dismisses the dock")
        until(handle, "collapsed native handle")
        assert not dock()
        idle = shot("01-handle")
        press()
        # The seat keeps the pressed surface, including while a drag is above its rectangle.
        def preview_width():
            return max((w for name, w, _, _ in frames() if name == "Dock"), default=0)

        lifts = []
        for lift in (12, 24, 34):
            move(640, 708 - lift)
            previous = lifts[-1] if lifts else 144
            width = until(lambda: (w := preview_width()) > previous and w, "progressive lift widens the dock")
            lifts.append(width)
        move(640, 684)
        until(lambda: preview_width() == lifts[1], "reversing the lift restores its exact width")
        expanding = shot("02-partial")
        assert ImageChops.difference(idle.crop((0,580,1280,719)), expanding.crop((0,580,1280,719))).getbbox()
        move(640,701)
        pointer.send("release")
        until(lambda: sum(row[0] == "Dock" for row in frames()) == 1, "short swipe retracts")
        press()
        move(730,705)
        pointer.send("release")
        assert not dock(), "horizontal movement unexpectedly activated the dock"

        press()
        move(640,657)
        full = until(lambda: (row:=visible_dock()) and "More dock items" not in row[3] and row, "held contact reveals full preview")
        held_width = full[1]
        pointer.send("release")
        settled = until(lambda: (row := visible_dock()) and row[1] == held_width and "More dock items" not in row[3] and row, "interactive dock after hold")
        shot("03-settled")
        assert "More dock items" not in settled[3], (held_width,settled[:3],list(settled[3]))
        apps = settled[3][APPS].get_extents(Atspi.CoordType.WINDOW)
        move((1280-settled[1])//2+apps.x+apps.width//2,720-10-settled[2]+apps.y+apps.height//2)
        pointer.send("press")
        pointer.send("release")
        until(lambda: any("Search apps and actions" in row[3] for row in frames()), "settled dock launches Applications")
        move(25,380);pointer.send("press");pointer.send("release")
        until(lambda: not any("Search apps and actions" in row[3] for row in frames()), "launcher dismissal")
        preferences.write_text('{"theme":"graphite","language":0,"animation":5,"effects":1}')
        time.sleep(.75)
        press()
        move(640,684)
        time.sleep(.25)
        assert sum(row[0] == "Dock" for row in frames()) == 1, "reduced motion painted a partial preview"
        pointer.send("release")
        press();pointer.send("release")
        until(visible_dock, "click opens dock with reduced motion")
        dismiss()

        app = "org.mainline.DockFixture"
        client = stack.enter_context(process(["foot", "-a", app, "sleep", "240"], env, out/"client.log"))
        window = wait_for(lambda: next((w for w in state()["windows"] if w["app"] == app), None), "external window", client)
        def overview():
            return any(name == "Window overview" for name, *_ in frames())

        preferences.write_text('{"theme":"graphite","language":0,"animation":3,"effects":1}')
        time.sleep(.75)
        press()
        move(640,595)
        until(overview, "holding a long lift paints the window overview")
        move(640,688)
        until(lambda: not overview(), "reversing below the overview threshold retracts the preview")
        move(640,595)
        until(overview, "long lift restores the overview preview")
        pointer.send("release")
        until(overview, "release commits the real-window overview")
        move(25,380);pointer.send("press");pointer.send("release")
        until(lambda: not overview(), "overview fade completes before checking the fullscreen strip")
        run(control,"window",str(window["id"]),"fullscreen")
        until(lambda: any(w["fullscreen"] for w in state()["windows"]), "fullscreen")
        before = shot("04-fullscreen")
        press();pointer.send("release")
        until(visible_dock, "click reveals dock over fullscreen")
        expanded = shot("05-fullscreen-after-click")
        assert ImageChops.difference(before.crop((400,635,880,720)),expanded.crop((400,635,880,720))).getbbox()
        dismiss()
        until(lambda: any(w["id"] == window["id"] and w["fullscreen"] for w in state()["windows"]),
              "fullscreen survives dock dismissal")
        run(control,"window",str(window["id"]),"fullscreen")
        run(control,"window",str(window["id"]),"close")
        until(lambda: not state()["windows"], "close fullscreen fixture")
        mode(2560,1440)
        save_profile(dock_mode="always")
        first = until(lambda: (row := visible_dock()) and not handle() and row[1] == held_width and row,
                      "settled empty dock on wide output")
        for i, app_id in enumerate(fixtures):
            stack.enter_context(process(["foot", "-a", app_id, "sleep", "240"], env, out / f"client-{i}.log"))
            if i == 1:
                growing = until(lambda: (row := dock()) and len(state()["windows"]) == 2 and
                                first[1] < row[1] < first[1] + 140 and row[1],
                                "the two running windows show an intermediate dock width")
                until(lambda: (row := dock()) and row[1] == first[1] + 140,
                      "the permanent dock settles at the width of two additional slots")
        pinned.extend(app + ".desktop" for app in fixtures)
        save_profile()
        until(lambda: len(state()["windows"]) == 16,"16 independent windows")
        wide = until(lambda: (row := dock()) and sum(k.startswith("org.mainline.DockOverflow") for k in row[3]) == 16 and row,
                     "all windows fit in the wide dock")
        assert wide[1] > first[1] and "More dock items" not in wide[3]
        mode(wide[1]+24,1080)
        until(lambda: (row:=dock()) and row[1] == wide[1] and "More dock items" not in row[3],"exact fit has no arrows")
        mode(wide[1] + 16, 1080)
        until(lambda: (row := dock()) and "More dock items" in row[3], "eight pixels of overflow shows arrows")
        narrow_width, narrow_height = 720, 1280
        narrow_dock_width = narrow_width - 24  # Two 12-lp margins, matching the exact-fit case above.
        mode(narrow_width, narrow_height)
        narrow = until(lambda: (row := dock()) and row[1] == narrow_dock_width
                       and "More dock items" in row[3] and row,
                       "narrow dock fits the new output and offers scroll cues")
        assert shot("06-narrow").size == (narrow_width, narrow_height)
        def keys():
            row=dock()
            return set(row[3]) if row else set()
        before_keys=keys()
        direction="Previous dock items" if narrow[3]["Previous dock items"].get_state_set().contains(Atspi.StateType.ENABLED) else "More dock items"
        assert click(direction)
        until(lambda: (after:=keys()) and after != before_keys,"scroll changes the visible app names")
        windows = {w["app"]: str(w["id"]) for w in state()["windows"]}
        run(control, "window", windows[fixtures[0]], "focus")
        until(lambda: fixtures[0] in keys(), "first focused app is visible")
        run(control, "window", windows[fixtures[-1]], "focus")
        until(lambda: fixtures[-1] in keys(), "external focus reveals an off-screen dock app")
        while (row := dock()) and row[3]["Previous dock items"].get_state_set().contains(Atspi.StateType.ENABLED):
            assert click("Previous dock items")
            time.sleep(.05)
        assert fixtures[-1] not in keys()
        assert click("More dock items")
        until(lambda: (row := dock()) and row[3]["Previous dock items"].get_state_set().contains(Atspi.StateType.ENABLED),
              "manual scrolling advances")
        manual_keys = keys()
        run(control, "window", windows[fixtures[1]], "close")
        until(lambda: len(state()["windows"]) == 15, "unrelated window closed")
        time.sleep(.2)
        assert manual_keys == keys(), "refresh must preserve the user's scroll offset"

        save_profile(dock_mode="gesture")
        until(handle, "collapsed handle on the narrow output")
        pointer.send("move 360 1268 720 1280")
        pointer.send("press")
        pointer.send("release")
        until(lambda: (row := visible_dock()) and row[1] == narrow_dock_width and "More dock items" in row[3],
              "gesture dock fits the same narrow width and has overflow")
        mode(2560,1440)
        until(lambda: (row:=dock()) and row[1] == wide[1] and "More dock items" not in row[3],"restored wide dock")
        shot("07-wide")
        del pinned[5:]
        save_profile()
        for app in fixtures[2:-1]:
            run(control, "window", windows[app], "close")
        few = until(lambda: (row := visible_dock()) and len(state()["windows"]) == 2 and
                    first[1] < row[1] < wide[1] and row, "open gesture dock shrinks with remaining windows")
        for app in (fixtures[0], fixtures[-1]):
            run(control, "window", windows[app], "close")
        until(lambda: (row := visible_dock()) and not state()["windows"] and row[1] == first[1],
              "empty gesture dock returns to its natural width")
        (out/"receipt.json").write_text(json.dumps({"gesture":"real seat pointer grab", "settled_width":held_width,
             "empty_width":first[1],"wide_width":wide[1],"narrow_width":narrow[1],"windows":16,
             "two_window_width":few[1],"permanent_growing_width":growing,"lift_widths":lifts,
             "external_focus_revealed":True,"manual_scroll_preserved":True,
             "reduced_motion":True,"fullscreen_gesture_reveals_dock":True},indent=2)+"\n")


if __name__ == "__main__":
    start_private_test()
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifacts",required=True,type=Path)
    parser.add_argument("--compositor",type=Path,default=ROOT/"compositor/mainline-compositor")
    parser.add_argument("--control",type=Path,default=ROOT/"compositor/mainline-desktop-control")
    args=parser.parse_args()
    args.artifacts.mkdir(parents=True,exist_ok=True)
    exercise(args.artifacts.resolve(),args.compositor.resolve(),args.control.resolve())
