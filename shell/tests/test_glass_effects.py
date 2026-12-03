#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check the Ukrainian Settings and Glass pages through Wayland and AT-SPI."""
import argparse
from contextlib import closing
import json
import os
from pathlib import Path
import re
from statistics import median
import subprocess
import tempfile
import time

from PIL import Image, ImageChops
import gi
gi.require_version("Atspi", "2.0")
from gi.repository import Atspi, GLib

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import ROOT, VirtualPointer, wait_for


def child(parent, name, role, pid=None):
    try:
        parent.clear_cache()
        for i in range(parent.get_child_count()):
            node = parent.get_child_at_index(i)
            if (node and node.get_role() == role and node.get_name() == name and
                    (pid is None or node.get_process_id() == pid)):
                return node
    except GLib.Error:
        pass
    return None


def heading_bounds(frame, back):
    # The heading keeps its relationship to Back when search moves columns.
    x, y, width, height = back
    fixed_mobile = (width, height) == (48, 48)
    if fixed_mobile:
        box = (x + 56, y - 4, x + 308, y + height + 4)
        min_width = 100
    else:
        sx, sy = width / 76, height / 84
        origin_x, origin_y = x - 16 * sx, y - 84 * sy
        box = tuple(round(v) for v in (origin_x + 99 * sx, origin_y + 84 * sy,
                                       origin_x + 690 * sx, origin_y + 172 * sy))
        min_width = 170 * sx
    with Image.open(frame) as image:
        ink = image.convert("RGB").crop(box).convert("L").point(lambda value: 255 if value < 80 else 0)
        bounds = ink.getbbox()
    assert bounds and bounds[2] - bounds[0] > min_width, (box, bounds)
    assert 0 < bounds[1] < bounds[3] < box[3] - box[1], (box, bounds)
    return [box[0] + bounds[0], box[1] + bounds[1], box[0] + bounds[2], box[1] + bounds[3]]


def balanced_card_edges(frame, cards):
    with Image.open(frame) as image:
        luminance = image.convert("L")
    pixel = luminance.load()
    result = {}
    left = min(rect[0] for rect in cards.values())
    for name, (x, y, width, height) in cards.items():
        assert height >= 70, (name, width, height)
        right, bottom = x + width - 1, y + height - 1
        jumps = []
        for offset in range(2, 8):
            for row in (y + offset, bottom - offset):
                jumps.extend((abs(pixel[x, row] - pixel[x - 1, row]),
                              abs(pixel[right, row] - pixel[right + 1, row])))
            for column in (x + offset, right - offset):
                jumps.extend((abs(pixel[column, y] - pixel[column, y - 1]),
                              abs(pixel[column, bottom] - pixel[column, bottom + 1])))
        corner_jump = sorted(jumps)[len(jumps) * 95 // 100]

        # Sample the side away from the adjacent card so its shadow cannot
        # contaminate the distant background measurement.
        edge, direction = (x, -1) if x == left else (right, 1)
        shadow = median(pixel[edge + 12 * direction, row] - pixel[edge + 2 * direction, row]
                        for row in range(y + height // 3, y + height * 2 // 3))
        result[name] = {"corner_luma_jump_p95": corner_jump, "outside_shadow_luma_drop": shadow}
    assert all(edge["corner_luma_jump_p95"] <= 8 and edge["outside_shadow_luma_drop"] >= 3
               for edge in result.values()), result
    return result


def exercise(out, stage):
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    lib = stage / "lib/mainline-shell" if stage else ROOT / "shell"
    renderer = lib / "mainline-shell" if stage else ROOT / "ui/mainline-shell"
    helper = lib / "glass_gpu" if stage else ROOT / "ui/mainline-shell-glass-gpu"
    env = dict(os.environ, LANGUAGE="uk", WLR_BACKENDS="headless", WLR_RENDERER="pixman",
               WLR_LIBINPUT_NO_DEVICES="1", MAINLINE_SHELL_LIBDIR=str(lib),
               MAINLINE_SHELL_IIO_ROOT=str(runtime / "absent-iio"),
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    if stage:
        compositor_command = [lib / "mainline-compositor", "--headless-test"]
        env.update(MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_SESSION_PROFILE="mobile", WLR_HEADLESS_OUTPUTS="1",
                   MAINLINE_SHELL_PROFILE="1")
    else:
        conf = runtime / "sway.conf"
        conf.write_text("xwayland disable\noutput * mode 540x1204\nseat seat0 fallback true\n")
        compositor_command = ["sway", "-c", conf]
    config = Path(env["XDG_CONFIG_HOME"])
    config.mkdir(mode=0o700)
    prefs = config / "mainline-shell/settings.json"
    prefs.parent.mkdir(mode=0o700)
    prefs.write_text(json.dumps({"theme":"daylight", "effects":1, "animation":5, "language":1}))
    fixture_name = "000 Mainline glass fixture"
    if stage:
        applications = Path(env["XDG_DATA_HOME"]) / "applications"
        applications.mkdir(parents=True)
        icon = applications / "mainline-glass-fixture.png"
        Image.new("RGB", (32, 32), (224, 36, 152)).save(icon)
        (applications / "mainline-glass-fixture.desktop").write_text(
            f"[Desktop Entry]\nType=Application\nName={fixture_name}\nExec=/usr/bin/true\nIcon={icon}\n")
    modes = ("Вимк.", "Збалансовано", "Максимально")
    receipt = {}
    with process(compositor_command, env, out / "compositor.log") as compositor:
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                                           "display", compositor)
        if not stage:
            env["SWAYSOCK"] = str(wait_for(lambda: next(runtime.glob("sway-ipc*.sock"), None), "IPC", compositor))
        Atspi.init()
        desktop = Atspi.get_desktop(0)
        cmd = [renderer, "--shell", "--gpu", helper, "--shell-helper", lib / "desktop.py"]
        with closing(VirtualPointer(runtime, env)) as pointer:
            for label, width, height, initial in (("portrait",540,1204,1), ("landscape",1204,540,2)):
                if stage:
                    subprocess.run(["wlr-randr", "--output", "HEADLESS-1", "--custom-mode", f"{width}x{height}@60Hz"],
                                   env=env, check=True, timeout=5)
                else:
                    ack = json.loads(subprocess.check_output(["swaymsg","-r",f"output HEADLESS-1 mode {width}x{height}"],env=env))
                    assert ack[0]["success"], ack
                with process(cmd, env, out / (label+".log")) as shell:
                    def get(parent, name, role):
                        return wait_for(lambda: child(parent, name, role), name, shell)
                    def bounds(node):
                        b = node.get_extents(Atspi.CoordType.WINDOW)
                        assert b.width>0 and b.height>0 and 0<=b.x<b.x+b.width<=width and 0<=b.y<b.y+b.height<=height, (node.get_name(), b)
                        return [b.x,b.y,b.width,b.height]
                    def tap(node):
                        x,y,w,h=bounds(node)
                        pointer.send(f"move {x+w//2} {y+h//2} {width} {height}")
                        time.sleep(.045)
                        pointer.send("press")
                        time.sleep(.045)
                        pointer.send("release")
                    def capture(name):
                        # The native capture includes the pointer. Park it clear
                        # of the heading and effect controls before sampling ink.
                        pointer.send(f"move {width - 1} {height - 1} {width} {height}")
                        time.sleep(.28)
                        subprocess.run(["grim","-o","HEADLESS-1",out/f"{label}-{name}.png"],env=env,check=True)
                    def current_home():
                        current_app = child(desktop, "Mainline Shell", Atspi.Role.APPLICATION, shell.pid)
                        if current_app is not None:
                            home_frame = child(current_app, "Домівка", Atspi.Role.FRAME)
                            if home_frame is not None:
                                return current_app, home_frame

                    try:
                        app, home = wait_for(current_home, "Ukrainian Home of the current renderer", shell)
                    except RuntimeError:
                        capture("startup-timeout")
                        raise
                    if stage and initial == 1:
                        shader_log = out / (label + ".log")
                        wait_for(lambda: re.search(r"helper_us=[1-9]\d*", shader_log.read_text()),
                                 "presented Balanced GLES Home", shell, timeout=25)
                        names = ("Файли", "Браузер", "Термінал", "Плеєр")
                        cards = {name: bounds(get(home, name, Atspi.Role.PUSH_BUTTON)) for name in names}
                        capture("balanced-favorites")
                        receipt["balanced_favorite_edges"] = balanced_card_edges(
                            out / f"{label}-balanced-favorites.png", cards)
                        tap(get(home, "Програми", Atspi.Role.PUSH_BUTTON))
                        apps = get(app, "Програми", Atspi.Role.FRAME)
                        cards = {name: bounds(get(apps, name, Atspi.Role.PUSH_BUTTON))
                                 for name in names + ("Налаштування", "Вікна", fixture_name)}
                        capture("balanced-apps")
                        apps_frame = out / f"{label}-balanced-apps.png"
                        receipt["balanced_app_edges"] = balanced_card_edges(apps_frame, cards)
                        with Image.open(apps_frame) as image:
                            x, y = cards[fixture_name][:2]
                            red, green, blue = image.convert("RGB").getpixel((x + 28, y + 27))
                            assert red > 180 and green < 80 and blue > 110, (red, green, blue)
                        tap(get(apps, "Дім", Atspi.Role.PUSH_BUTTON))
                        home = get(app, "Домівка", Atspi.Role.FRAME)
                    tap(get(home,"Панель",Atspi.Role.PUSH_BUTTON))
                    panel = get(app,"Панель",Atspi.Role.FRAME)
                    volume = get(panel,"Гучність",Atspi.Role.SLIDER)
                    assert volume.get_value_iface() is not None
                    # The frame becomes accessible before the opening shade stops moving.
                    time.sleep(.35)
                    tap(get(panel,"Закрити",Atspi.Role.PUSH_BUTTON))
                    home = get(app,"Домівка",Atspi.Role.FRAME)
                    tap(get(home,"Налаштування",Atspi.Role.PUSH_BUTTON))
                    settings = get(app,"Налаштування",Atspi.Role.FRAME)
                    back_box = bounds(get(settings,"Назад",Atspi.Role.PUSH_BUTTON))
                    search_box = bounds(get(settings,"Пошук налаштувань",Atspi.Role.ENTRY))
                    screen_box = bounds(get(settings,"Екран",Atspi.Role.PUSH_BUTTON))
                    appearance = get(settings,"Оформлення",Atspi.Role.PUSH_BUTTON)
                    appearance_box = bounds(appearance)
                    if stage:
                        assert back_box[2:] == [48,48] and search_box[3] == 48
                        assert appearance_box[3] == screen_box[3] == 64
                    assert search_box[1]+search_box[3]<=screen_box[1]
                    if width>height:
                        assert screen_box[0]+screen_box[2]<=appearance_box[0]
                    else:
                        assert screen_box[1]+screen_box[3]<=appearance_box[1]
                        assert screen_box[0]==appearance_box[0] and screen_box[2]==appearance_box[2]
                    capture("settings")
                    title = heading_bounds(out / f"{label}-settings.png", back_box)
                    search_layout = None
                    if stage:
                        tap(get(settings,"Пошук налаштувань",Atspi.Role.ENTRY))
                        enter = get(settings,"Enter",Atspi.Role.PUSH_BUTTON)
                        ex, ey, _, eh = bounds(enter)
                        sx, sy, sw, sh = bounds(get(settings,"Пошук налаштувань",Atspi.Role.ENTRY))
                        assert eh == sh == 48 and (ex >= sx+sw or ey >= sy+sh)
                        if width>height:
                            assert ex >= sx+sw, (ex, sx, sw)
                        tap(get(settings,"b",Atspi.Role.PUSH_BUTTON))
                        get(settings,"Bluetooth",Atspi.Role.PUSH_BUTTON)

                        def search_query():
                            entry = child(settings,"Пошук налаштувань",Atspi.Role.ENTRY)
                            return Atspi.Text.get_text(entry,0,-1) if entry else None

                        assert search_query() == "b"
                        capture("search-keyboard")
                        clear_with_keyboard = bounds(get(settings,"Clear search",Atspi.Role.PUSH_BUTTON))
                        tap(get(settings,"Enter",Atspi.Role.PUSH_BUTTON))

                        def clear_in_expanded_search():
                            if child(settings,"Enter",Atspi.Role.PUSH_BUTTON):
                                return None
                            clear = child(settings,"Clear search",Atspi.Role.PUSH_BUTTON)
                            if clear:
                                rect = clear.get_extents(Atspi.CoordType.WINDOW)
                                if (rect.y == search_box[1] and rect.width == rect.height == search_box[3]
                                        and rect.x + rect.width == search_box[0] + search_box[2]):
                                    return clear

                        # The side keyboard squeezes the search row in landscape,
                        # and Clear exists even before Enter has closed the keyboard.
                        try:
                            clear = wait_for(clear_in_expanded_search, "Clear search in the expanded row after Enter", shell)
                            clear_without_keyboard = bounds(clear)
                            assert search_query() == "b"
                            if width > height:
                                assert clear_without_keyboard[0] > clear_with_keyboard[0]
                            tap(clear)
                            wait_for(lambda: search_query() == "" and
                                             child(settings,"Clear search",Atspi.Role.PUSH_BUTTON) is None,
                                     "cleared search query after a pointer click", shell)
                        except RuntimeError:
                            capture("search-transition-timeout")
                            raise
                        search_layout = {"clear_with_keyboard":clear_with_keyboard,
                                         "clear_without_keyboard":clear_without_keyboard}
                        appearance = get(settings,"Оформлення",Atspi.Role.PUSH_BUTTON)
                    tap(appearance)
                    appearance_page = get(app,"Оформлення",Atspi.Role.FRAME)
                    capture("appearance")
                    tap(get(appearance_page,"Тема",Atspi.Role.PUSH_BUTTON))
                    themes = get(app,"Тема",Atspi.Role.FRAME)
                    theme_names = ("Graphite", "Daylight", "Aurora", "AMOLED")

                    def current_theme(name):
                        radios = [get(themes, theme, Atspi.Role.RADIO_BUTTON) for theme in theme_names]
                        assert all(radio.get_state_set().contains(Atspi.StateType.CHECKABLE) for radio in radios)
                        return [radio.get_state_set().contains(Atspi.StateType.CHECKED) for radio in radios] == [
                            theme == name for theme in theme_names]

                    assert current_theme("Daylight")
                    assert get(themes,"Aurora",Atspi.Role.RADIO_BUTTON).do_action(0)
                    wait_for(lambda: current_theme("Aurora"), "accessible theme selection", shell)
                    assert get(themes,"Скасувати зміну",Atspi.Role.PUSH_BUTTON).do_action(0)
                    wait_for(lambda: current_theme("Daylight"), "accessible theme selection after undo", shell)
                    tap(get(themes,"Назад",Atspi.Role.PUSH_BUTTON))
                    appearance_page = get(app,"Оформлення",Atspi.Role.FRAME)
                    tap(get(appearance_page,"Скло",Atspi.Role.PUSH_BUTTON))
                    glass = get(app,"Скло",Atspi.Role.FRAME)
                    def options():
                        return [get(glass,name,Atspi.Role.RADIO_BUTTON) for name in modes]
                    def selected():
                        return [n.get_state_set().contains(Atspi.StateType.CHECKED) for n in options()]
                    def selection(index):
                        return selected() == [i==index for i in range(3)]
                    wait_for(lambda: selection(initial),"restored effect",shell)
                    assert all(n.get_state_set().contains(Atspi.StateType.CHECKABLE) for n in options())
                    targets=[bounds(n) for n in options()]
                    assert all(targets[n][0]+targets[n][2] <= targets[n+1][0] for n in range(2))
                    for index in (0,1,2):
                        if index==1:
                            assert options()[index].do_action(0)
                        else:
                            tap(options()[index])
                        wait_for(lambda: selection(index) and json.loads(prefs.read_text())["effects"]==index,"selected + saved "+modes[index],shell)
                        capture(("off","balanced","maximum")[index])
                    settings_slider = None
                    if stage:
                        assert all(rect[3] == 48 for rect in targets), targets
                        assert bounds(get(glass,"Назад",Atspi.Role.PUSH_BUTTON))[2:] == [48,48]
                        direction = get(glass,"Напрямок світла",Atspi.Role.SLIDER)
                        sx, sy, sw, sh = bounds(direction)
                        settings_slider = [sx,sy,sw,sh]
                        assert sh == 48 and direction.get_minimum_value() == 0 and direction.get_maximum_value() == 359
                        if width > height:
                            assert targets[-1][0]+targets[-1][2]<=sx, (targets,settings_slider)
                        assert direction.set_current_value(30)
                        wait_for(lambda: direction.get_current_value()==30 and json.loads(prefs.read_text())["glass_light"]==30,
                                 "AT-SPI light direction saved",shell)
                        pointer.send(f"move {sx+sw//3} {sy+sh//2} {width} {height}")
                        pointer.send("press")
                        pointer.send(f"move {sx+2*sw//3} {sy+sh//2} {width} {height}")
                        pointer.send("release")
                        wait_for(lambda: 230 <= direction.get_current_value() <= 250, "light slider drag", shell)
                        direction_value = direction.get_current_value()
                        pointer.send(f"move {sx+sw//2} {sy+sh//2} {width} {height}")
                        pointer.send("press")
                        pointer.send(f"move {sx+sw//2} {sy+sh//2-80} {width} {height}")
                        pointer.send("release")
                        wait_for(lambda: json.loads(prefs.read_text())["glass_light"]==direction_value,
                                 "vertical swipe preserves value",shell)
                        pointer.send(f"move {sx+sw//2} {height//2} {width} {height}")
                        pointer.send("scroll 300")

                    reflection = get(glass,"Відбиття на склі",Atspi.Role.TOGGLE_BUTTON)
                    tilt = get(glass,"Світло стежить за телефоном",Atspi.Role.TOGGLE_BUTTON)
                    assert not tilt.get_state_set().contains(Atspi.StateType.SENSITIVE)
                    def has_reflection():
                        current = get(glass,"Відбиття на склі",Atspi.Role.TOGGLE_BUTTON)
                        current.clear_cache()
                        return current.get_state_set().contains(Atspi.StateType.CHECKED)
                    def reflection_saved(enabled):
                        return json.loads(prefs.read_text()).get("glass_mirror",True)==enabled and has_reflection()==enabled
                    assert has_reflection()
                    if stage:
                        name=reflection.get_name()
                        def reflected_row():
                            row=child(glass,name,Atspi.Role.TOGGLE_BUTTON)
                            return row if row and row.get_extents(Atspi.CoordType.WINDOW).height==60 else None
                        tap(wait_for(reflected_row,"full reflection touch target after scrolling",shell))
                    else:
                        assert reflection.do_action(0)
                    try:
                        wait_for(lambda: reflection_saved(False), "reflection disabled", shell)
                    except RuntimeError as error:
                        capture("failed-reflection")
                        raise RuntimeError(f"{error}; settings={prefs.read_text()}") from error
                    assert get(glass,"Відбиття на склі",Atspi.Role.TOGGLE_BUTTON).do_action(0)
                    wait_for(lambda: reflection_saved(True), "reflection restored", shell)
                    gpu_toggle=get(glass,"Скло на GPU",Atspi.Role.TOGGLE_BUTTON)
                    assert gpu_toggle.get_state_set().contains(Atspi.StateType.CHECKABLE)
                    gpu=bounds(gpu_toggle)
                    if stage:
                        assert gpu[3] == 60
                        reset = get(glass,"Скинути світло і скло",Atspi.Role.PUSH_BUTTON)
                        assert bounds(reset)[3] == 48 and reset.do_action(0)
                        wait_for(lambda: json.loads(prefs.read_text())["glass_light"]==315,"reset saved",shell)
                        capture("overflow-actions")
                    elif width>height:
                        assert targets[-1][0]+targets[-1][2]<=gpu[0], (targets,gpu)
                    receipt[label]={"size":[width,height],"screen":screen_box,"appearance":appearance_box,
                                    "title_ink_xyxy":title,"search_box":search_box,
                                    "accessible_theme_selection_and_undo":True,"accessible_panel_volume":"Гучність",
                                    "effect_radio_controls":targets,"gpu":gpu,"light_slider_bounds":settings_slider,
                                    "initial_effect":initial,"saved":2}
                    if stage:
                        receipt[label]["search_keyboard_transition"] = search_layout
                        tap(get(glass,"Назад",Atspi.Role.PUSH_BUTTON))
                        appearance_page = get(app,"Оформлення",Atspi.Role.FRAME)
                        tap(get(appearance_page,"Анімації",Atspi.Role.PUSH_BUTTON))
                        animations = get(app,"Анімації",Atspi.Role.FRAME)
                        slide = get(animations,"Ковзання",Atspi.Role.RADIO_BUTTON)
                        off = get(animations,"Вимк.",Atspi.Role.RADIO_BUTTON)
                        assert off.get_state_set().contains(Atspi.StateType.CHECKED)
                        ax, ay, aw, ah = bounds(slide)
                        assert ah == 74 and bounds(off)[3] == ah
                        if width > height:
                            assert bounds(off)[0] > ax
                        assert child(animations,"Додатки",Atspi.Role.PUSH_BUTTON) is None
                        pointer.send(f"move {ax+aw//2} {ay+ah//2} {width} {height}")
                        pointer.send("press")
                        pointer.send("release")
                        crops = []
                        for sample in range(5):
                            path = out / f"{label}-animation-{sample}.png"
                            subprocess.run(["grim", "-o", "HEADLESS-1", path],env=env,check=True)
                            with Image.open(path) as frame:
                                crops.append(frame.convert("RGB").crop((ax+16,ay+21,ax+62,ay+54)))
                            time.sleep(.048)
                        assert any(ImageChops.difference(crops[1], crop).getbbox() for crop in crops[2:]), (
                            "animation preview never advanced after selection", label)
                        watch = out / (label+".log")
                        wait_for(lambda: json.loads(prefs.read_text())["animation"]==2 and
                                 slide.get_state_set().contains(Atspi.StateType.CHECKED),"selected slide",shell)
                        previous = watch.read_text().count("[recovery-ui:transition]")
                        tap(get(animations,"Назад",Atspi.Role.PUSH_BUTTON))
                        for sample in range(4):
                            path = out / f"{label}-page-slide-{sample}.png"
                            subprocess.run(["grim", "-o", "HEADLESS-1", path],env=env,check=True)
                            time.sleep(.025)
                        appearance_page = get(app,"Оформлення",Atspi.Role.FRAME)
                        wait_for(lambda: watch.read_text().count("[recovery-ui:transition]")==previous+1,
                                 "real slide transition finishes on first change from Off",shell)
                        match = re.findall(r"\[recovery-ui:transition\] kind=5 frames=(\d+) elapsed_ms=(\d+) worst_ms=(\d+)",
                                           watch.read_text())[-1]
                        assert int(match[0]) >= 2, match
                        tap(get(appearance_page,"Анімації",Atspi.Role.PUSH_BUTTON))
                        animations = get(app,"Анімації",Atspi.Role.FRAME)
                        wait_for(lambda: watch.read_text().count("[recovery-ui:transition]")==previous+2,
                                 "return transition",shell)
                        tap(get(animations,"Вимк.",Atspi.Role.RADIO_BUTTON))
                        wait_for(lambda: json.loads(prefs.read_text())["animation"]==5,"motion disabled",shell)
                        tap(get(animations,"Назад",Atspi.Role.PUSH_BUTTON))
                        get(app,"Оформлення",Atspi.Role.FRAME)
                        time.sleep(.45)
                        assert watch.read_text().count("[recovery-ui:transition]")==previous+2
                        receipt[label]["animation_preview_advances_and_off_stops_page_transitions"]=True
                        receipt[label]["slide_submission_timing"] = dict(zip(("frames","elapsed_ms","worst_ms"),map(int,match)))
    (out/"result.json").write_text(json.dumps(receipt,indent=2)+"\n")
    print("PASS Ukrainian Panel, Settings and Glass, theme selection and undo, pointer, and both orientations")


if __name__=="__main__":
    start_private_test()
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifacts",type=Path)
    parser.add_argument("--stage", type=Path, help="usr directory of the extracted desktop package")
    args=parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        target=args.artifacts or Path(temp)
        target.mkdir(parents=True,exist_ok=True)
        exercise(target, args.stage.resolve() if args.stage else None)
