# SPDX-License-Identifier: MIT
"""Style the compositor's PAM locker using the shell's active theme."""
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import stat
import subprocess
import tempfile
import time

from common import require, runtime_directory


def android_owns_lock():
    return (os.environ.get("MAINLINE_SHELL_NESTED") == "1"
            and os.environ.get("MAINLINE_SHELL_ANDROID_PREVIEW") == "1")


def lock_preferences():
    colors = ("0e1013", "191c21", "f4f5f7", "ff9a4b", "2b1605")
    language = None
    reduce_motion = True
    daylight = False
    config = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")
    try:
        settings = json.loads((config / "mainline-shell/settings.json").read_text())
        if not isinstance(settings, dict):
            return colors, language, reduce_motion, daylight
        language = settings.get("language")
        reduce_motion = settings.get("animation", "off") in (5, "off")
        daylight = settings.get("theme") == "daylight" and settings.get("effects") != 0
        values = settings.get("lock_palette", [])
        if len(values) == 5 and all(type(v) is int and 0 <= v <= 0xffffff for v in values):
            colors = tuple(f"{value:06x}" for value in values)
    except (OSError, ValueError, TypeError):
        pass
    return colors, language if type(language) is int else None, reduce_motion, daylight


# Recovery's Daylight page (ui/theme.h, ui/theme_assets.h backdrop_daylight): peach above,
# lavender and blue through the middle, mint below. Composed from color so it fits any output.
DAYLIGHT_BACKDROP = """
        background-color: #e3e4f9;
        background-image:
            radial-gradient(ellipse farthest-side at 100% 0%, alpha(#fbd3c6, .95), alpha(#fbd3c6, 0)),
            radial-gradient(ellipse farthest-side at 0% 42%, alpha(#d7c4fb, .92), alpha(#d7c4fb, 0)),
            radial-gradient(ellipse farthest-side at 100% 72%, alpha(#b9d4f7, .9), alpha(#b9d4f7, 0)),
            radial-gradient(ellipse farthest-side at 0% 100%, alpha(#c6ecdb, .95), alpha(#c6ecdb, 0)),
            linear-gradient(180deg, #f5effb, #dfe2f8 55%, #dcecf1);
"""

# The PC lock in either theme: the account card of the session, a solid tile as in Recovery,
# without the glass rims. Colors come from the theme's lock palette.
DESKTOP_LOCK_CSS = """
    window.mainline-desktop-lock {
        background-image: radial-gradient(ellipse farthest-side at 50% 30%, alpha(@accent, .14), alpha(@accent, 0)),
            linear-gradient(170deg, shade(@bg, 1.35), @bg);
    }
    .mainline-desktop-lock #desktop-lock-auth-mark,
    .mainline-desktop-lock #desktop-lock-cover #lock-cover-mark { color: @text; }
    .mainline-desktop-lock #desktop-lock-auth-clock,
    .mainline-desktop-lock #desktop-lock-cover #mobile-lock-clock {
        font-family: Inter, Sans; font-size: 88px; font-weight: 300; font-feature-settings: "tnum";
    }
    .mainline-desktop-lock #desktop-lock-auth-date,
    .mainline-desktop-lock #desktop-lock-cover #mobile-lock-date { font-size: 19px; color: alpha(@text, .78); }
    .mainline-desktop-lock #desktop-lock-cover #mobile-lock-open {
        border: 0; background: transparent; box-shadow: none;
    }
    .mainline-desktop-lock #desktop-lock-cover #mobile-lock-open:hover { background: alpha(@text, .08); }
    .mainline-desktop-lock .desktop-lock-card {
        padding: 22px; border-radius: 26px; color: @text;
        border: 1px solid alpha(@text, .10); background-color: @panel;
        box-shadow: 0 18px 44px alpha(black, .34), 0 2px 6px alpha(black, .18);
    }
    .mainline-desktop-lock .desktop-lock-card label { color: @text; font-size: 15px; }
    .mainline-desktop-lock .desktop-lock-card #input-label { color: alpha(@text, .70); }
    .mainline-desktop-lock .desktop-lock-card #desktop-lock-account label { font-size: 17px; font-weight: 600; }
    .mainline-desktop-lock #desktop-lock-account image {
        color: @accent; background: alpha(@accent, .16); border-radius: 12px; padding: 5px;
    }
    .mainline-desktop-lock .desktop-lock-card #input-field,
    .mainline-desktop-lock .desktop-lock-card #unlock-button,
    .mainline-desktop-lock .desktop-lock-card #keyboard-toggle {
        font-size: 15px; min-height: 38px; padding: 0 12px; color: @text;
        border: 1px solid alpha(@text, .12); border-radius: 14px;
        background-image: none; background-color: mix(@panel, @text, .07); box-shadow: none;
    }
    .mainline-desktop-lock .desktop-lock-card #unlock-button,
    .mainline-desktop-lock .desktop-lock-card #keyboard-toggle { border-radius: 20px; }
    .mainline-desktop-lock .desktop-lock-card #input-field image,
    .mainline-desktop-lock .desktop-lock-card #keyboard-toggle image { color: @accent; }
    .mainline-desktop-lock .desktop-lock-card #input-field:focus {
        border-color: @accent; box-shadow: 0 0 0 3px alpha(@accent, .22);
    }
    .mainline-desktop-lock .desktop-lock-card #unlock-button.ready {
        color: @on_accent; border-color: transparent; background-color: @accent;
    }
    .mainline-desktop-lock .desktop-lock-card #unlock-button.ready label { color: @on_accent; }
    .mainline-desktop-lock .desktop-lock-card #unlock-button:hover,
    .mainline-desktop-lock .desktop-lock-card #keyboard-toggle:hover {
        box-shadow: 0 0 0 4px alpha(@accent, .14);
    }
    .mainline-desktop-lock .desktop-lock-card #unlock-button:active,
    .mainline-desktop-lock .desktop-lock-card #keyboard-toggle:checked {
        background-color: alpha(@accent, .30);
    }
    .mainline-desktop-lock .desktop-lock-card #unlock-button:disabled,
    .mainline-desktop-lock .desktop-lock-card #input-field:disabled { opacity: .66; }
    .mainline-desktop-lock .desktop-lock-card #lock-keys button {
        color: @text; background: mix(@panel, @text, .07); border: 0; border-radius: 10px;
        padding: 0 1px; box-shadow: none;
    }
    .mainline-desktop-lock .desktop-lock-card #lock-keys button:active { background: alpha(@accent, .35); }
    .mainline-desktop-lock.desktop-lock-touch .desktop-lock-card #input-field,
    .mainline-desktop-lock.desktop-lock-touch .desktop-lock-card #unlock-button,
    .mainline-desktop-lock.desktop-lock-touch .desktop-lock-card #keyboard-toggle { min-height: 46px; }
    .mainline-desktop-lock.desktop-lock-touch .desktop-lock-card #lock-keys button { min-height: 48px; }
"""

DESKTOP_DAYLIGHT_LOCK_CSS = """
    window.mainline-daylight-lock {""" + DAYLIGHT_BACKDROP + """        color: #1c1c2e;
    }
    .mainline-daylight-lock label { color: #1c1c2e; }
    .mainline-daylight-lock #desktop-lock-auth-mark,
    .mainline-daylight-lock #desktop-lock-cover #lock-cover-mark { color: #4a41e4; }
    .mainline-daylight-lock #desktop-lock-auth-date,
    .mainline-daylight-lock #desktop-lock-cover #mobile-lock-date { color: #58586e; }
    .mainline-daylight-lock .desktop-lock-card {
        border-color: alpha(white, .90); background-color: alpha(#fefdff, .94);
        box-shadow: 0 16px 40px alpha(#3a2f7a, .16), 0 2px 6px alpha(#3a2f7a, .08);
    }
    .mainline-daylight-lock .desktop-lock-card #input-label { color: #58586e; }
    .mainline-daylight-lock .desktop-lock-card #input-field {
        background-color: #eef0ff; border-color: #d5d5eb;
    }
    .mainline-daylight-lock .desktop-lock-card #unlock-button,
    .mainline-daylight-lock .desktop-lock-card #keyboard-toggle {
        background-color: #dde4ff; border-color: #c6d0fa;
    }
    .mainline-daylight-lock .desktop-lock-card #unlock-button.ready {
        border-color: transparent; background-image: linear-gradient(135deg, #6f4ef5, #283dde);
    }
    .mainline-daylight-lock .desktop-lock-card #unlock-button.ready label { color: white; }
    .mainline-daylight-lock .desktop-lock-card #lock-keys button {
        background: white; box-shadow: 0 1px 3px alpha(#3a2f7a, .16);
    }
"""

# The phone: Recovery's lock cover and password page (ui/recovery_ui.c render_lockscreen,
# render_lock_prompt), with sizes in fixed logical pixels; rotation reflows instead of scaling.
MOBILE_LOCK_CSS = """
    /* A blurred tint drawn as a soft-edged gradient, so no shadow is clipped at the screen edge. */
    .mainline-mobile-lock #mobile-lock-clock-card {
        margin: 6px 8px 2px; padding: 14px 40px; border: 0; box-shadow: none;
        background-image: radial-gradient(ellipse farthest-side, alpha(@accent, .30), alpha(@accent, .22) 55%,
            alpha(@accent, 0));
    }
    .mainline-mobile-lock .compact-cover #mobile-lock-clock-card { padding: 4px 32px; }
    .mainline-mobile-lock #lock-cover-mark { color: @text; }
    .mainline-mobile-lock #mobile-lock-back { color: @text; }
    .mainline-mobile-lock #mobile-lock-date { font-size: 18px; margin-top: 8px; }
    .mainline-mobile-lock #mobile-lock-cover #mobile-lock-open {
        border: 0; background: transparent; box-shadow: none; min-height: 48px; padding: 4px 16px;
    }
    .mainline-mobile-lock #mobile-lock-open label { font-size: 15px; }
    .mainline-mobile-lock #mobile-lock-back {
        min-width: 48px; min-height: 48px; padding: 0; margin: 6px 14px 0; border: 0;
        border-radius: 24px; background: mix(@panel, @text, .10); box-shadow: none;
    }
    .mainline-mobile-lock .mobile-lock-card {
        padding: 4px 0 12px; border: 0; background: transparent; box-shadow: none;
    }
    .mainline-mobile-lock #mobile-lock-title { font-size: 26px; font-weight: 700; }
    .mainline-mobile-lock #mobile-lock-account { font-size: 15px; color: alpha(@text, .72); margin-bottom: 6px; }
    .mainline-mobile-lock .mobile-lock-card #input-field {
        min-height: 62px; padding: 0 16px; margin: 0 4px 8px; font-size: 26px; color: @text;
        border: 1px solid alpha(@accent, .10); border-radius: 26px; box-shadow: none;
        background-color: alpha(@accent, .10);
        background-image: radial-gradient(ellipse farthest-side, alpha(@accent, .26), alpha(@accent, 0));
    }
    .mainline-mobile-lock .mobile-lock-card #input-field:focus { border-color: alpha(@accent, .45); }
    .mainline-mobile-lock .mobile-lock-card #input-field image { color: @accent; }
    .mainline-mobile-lock .pin-key {
        min-width: 76px; min-height: 76px; margin: 7px 14px; padding: 0; border: 0;
        border-radius: 38px; font-size: 34px; font-weight: 300; color: @text;
        background-image: none; background-color: mix(@panel, @text, .12);
        box-shadow: 0 4px 12px alpha(black, .28);
    }
    .mainline-mobile-lock .pin-key label { font-size: 34px; font-weight: 300; }
    .mainline-mobile-lock .pin-key:hover { box-shadow: 0 0 0 4px alpha(@accent, .22), 0 4px 12px alpha(black, .28); }
    .mainline-mobile-lock .pin-key:active { background-color: @accent; color: @on_accent; }
    .mainline-mobile-lock .pin-key:active label { color: @on_accent; }
    .mainline-mobile-lock .pin-side {
        min-width: 76px; min-height: 76px; margin: 7px 4px; padding: 0; border: 0;
        border-radius: 38px; background: transparent; box-shadow: none; color: @text;
    }
    .mainline-mobile-lock .pin-side label { font-size: 15px; }
    .mainline-mobile-lock .pin-side.erase label { font-size: 26px; }
    .mainline-mobile-lock .pin-side:hover, .mainline-mobile-lock .pin-side:active { background: alpha(@accent, .18); }
    .mainline-mobile-lock #mobile-lock-keyboard-icon { color: @text; }
    .mainline-mobile-lock.mobile-lock-short .pin-key,
    .mainline-mobile-lock.mobile-lock-short .pin-side {
        min-width: 64px; min-height: 64px; border-radius: 32px; margin: 4px 12px;
    }
    .mainline-mobile-lock.mobile-lock-short .pin-key label { font-size: 28px; }
    .mainline-mobile-lock.mobile-lock-compact .pin-key,
    .mainline-mobile-lock.mobile-lock-compact .pin-side {
        min-width: 44px; min-height: 44px; border-radius: 22px; margin: 1px 10px;
    }
    .mainline-mobile-lock.mobile-lock-compact .pin-key label { font-size: 20px; }
    .mainline-mobile-lock.mobile-lock-compact .pin-side label { font-size: 12px; }
    .mainline-mobile-lock.mobile-lock-compact #mobile-lock-title { font-size: 20px; }
    .mainline-mobile-lock.mobile-lock-compact .mobile-lock-card #input-field {
        min-height: 44px; font-size: 20px; margin-bottom: 2px;
    }
    .mainline-mobile-lock.mobile-lock-compact .mobile-lock-card { padding: 0; }
    .mainline-mobile-lock .mobile-lock-card #unlock-button,
    .mainline-mobile-lock .mobile-lock-card #keyboard-toggle {
        min-height: 46px; padding: 0 12px; border-radius: 24px; font-size: 17px; color: @text;
        border: 1px solid alpha(@text, .14); background-image: none;
        background-color: mix(@panel, @text, .08); box-shadow: none;
    }
    .mainline-mobile-lock .mobile-lock-card #unlock-button label { color: @text; font-size: 17px; }
    .mainline-mobile-lock .mobile-lock-card #unlock-button.ready {
        background-color: @accent; border-color: transparent;
    }
    .mainline-mobile-lock .mobile-lock-card #unlock-button.ready label { color: @on_accent; }
    .mainline-mobile-lock .mobile-lock-card #keyboard-toggle { min-width: 84px; }
    .mainline-mobile-lock .mobile-lock-card #keyboard-toggle:checked { background-color: alpha(@accent, .26); }
    .mainline-mobile-lock #lock-keys {
        padding: 6px; border-radius: 22px; border: 0; background-color: mix(@bg, @text, .05);
        box-shadow: 0 -2px 16px alpha(black, .18);
    }
    .mainline-mobile-lock #lock-keys button {
        font-size: 15px; min-height: 34px; min-width: 0; padding: 0; color: @text;
        border: 0; border-radius: 10px; background-image: none;
        background-color: mix(@panel, @text, .12); box-shadow: 0 1px 2px alpha(black, .25);
    }
    .mainline-mobile-lock.mobile-lock-compact #lock-keys { padding: 1px 3px; }
    .mainline-mobile-lock.mobile-lock-compact #lock-keys button { min-height: 18px; font-size: 12px; }
    .mainline-mobile-lock.mobile-lock-compact #lock-keys #lock-key-actions button { min-height: 22px; }
    .mainline-mobile-lock #lock-keys #lock-key-actions button { min-height: 46px; }
    .mainline-mobile-lock #lock-keys button:active { background-color: @accent; color: @on_accent; }
"""

MOBILE_DAYLIGHT_LOCK_CSS = """
    window.mainline-mobile-daylight-lock {""" + DAYLIGHT_BACKDROP + """        color: #1c1c2e;
    }
    .mainline-mobile-daylight-lock label { color: #1c1c2e; }
    .mainline-mobile-daylight-lock #mobile-lock-mark,
    .mainline-mobile-daylight-lock #lock-cover-mark { color: #1c1c2e; }
    .mainline-mobile-daylight-lock #mobile-lock-mark { color: #4a41e4; }
    .mainline-mobile-daylight-lock #mobile-lock-clock-card {
        background-image: radial-gradient(ellipse farthest-side, alpha(#9686f6, .62), alpha(#9d8ff7, .48) 58%,
            alpha(#a597f8, 0));
    }
    .mainline-mobile-daylight-lock #mobile-lock-account { color: #58586e; }
    .mainline-mobile-daylight-lock #mobile-lock-back { background: #dde4ff; }
    .mainline-mobile-daylight-lock .mobile-lock-card #input-field {
        color: #1c1c2e; border-color: alpha(#9d95f6, .20); background-color: alpha(#a49cf7, .34);
        background-image: radial-gradient(ellipse farthest-side, alpha(#8d84f5, .55), alpha(#9d95f6, .10));
    }
    .mainline-mobile-daylight-lock .mobile-lock-card #input-field:focus { border-color: alpha(#4a41e4, .40); }
    .mainline-mobile-daylight-lock .pin-key {
        background-color: #d6dcff; box-shadow: 0 5px 14px alpha(#3a2f7a, .16);
    }
    .mainline-mobile-daylight-lock .pin-key:active { background-color: #4a41e4; }
    .mainline-mobile-daylight-lock .pin-key:active label { color: white; }
    .mainline-mobile-daylight-lock .pin-side:hover,
    .mainline-mobile-daylight-lock .pin-side:active { background: alpha(#4a41e4, .12); }
    .mainline-mobile-daylight-lock .mobile-lock-card #unlock-button,
    .mainline-mobile-daylight-lock .mobile-lock-card #keyboard-toggle {
        background-color: #dde4ff; border-color: #c6d0fa;
    }
    .mainline-mobile-daylight-lock .mobile-lock-card #unlock-button.ready {
        border-color: transparent; background-image: linear-gradient(135deg, #6f4ef5, #283dde);
    }
    .mainline-mobile-daylight-lock .mobile-lock-card #unlock-button.ready label { color: white; }
    .mainline-mobile-daylight-lock #lock-keys {
        background-color: alpha(#f7f4fd, .86); box-shadow: 0 -2px 18px alpha(#3a2f7a, .14);
    }
    .mainline-mobile-daylight-lock #lock-keys button {
        background-color: white; box-shadow: 0 1px 3px alpha(#3a2f7a, .18);
    }
    .mainline-mobile-daylight-lock #lock-keys #lock-key-actions button { background-color: #dde4ff; }
    .mainline-mobile-daylight-lock #lock-keys button:active { background-color: #4a41e4; color: white; }
"""


def wait_for_gtk_lock(command, ready, env):
    # Keep one known child until the compositor acknowledges the lock. The
    # upstream daemon parent can time out while its grandchild is still starting.
    marker = shutil.which("touch")
    if marker is None:
        return False
    command.extend(["--lock-command", shlex.join([marker, "--", str(ready)])])
    # A caller capturing diagnostics must still see EOF when this launcher exits.
    try:
        stderr = subprocess.DEVNULL if stat.S_ISFIFO(os.fstat(2).st_mode) else None
    except OSError:
        stderr = subprocess.DEVNULL
    process = subprocess.Popen(command, start_new_session=True, stdin=subprocess.DEVNULL,
                               stdout=subprocess.DEVNULL, stderr=stderr, env=env)
    deadline = time.monotonic() + 10
    while True:
        if ready.is_file():
            return True
        if process.poll() is not None:
            return False
        if time.monotonic() >= deadline:
            # gtklock's graceful shutdown sends unlock. A timeout may already
            # have acquired the session, so leave that decision to Wayland.
            process.kill()
            process.wait()
            return False
        time.sleep(.025)


DAYLIGHT_PALETTE = ("f7f4fd", "fefdff", "1c1c2e", "4a41e4", "ffffff")


def gtk_lock_css(colors, *, daylight=False, mobile=False):
    # Daylight draws its own light page, so its text and accent must be the theme's, whatever
    # palette an older settings file still carries.
    bg, panel, text, accent, on_accent = DAYLIGHT_PALETTE if daylight else colors
    css = f"""
        @define-color bg #{bg};
        @define-color panel #{panel};
        @define-color text #{text};
        @define-color accent #{accent};
        @define-color on_accent #{on_accent};
        window {{ background-color: @bg; color: @text; }}
        #lock-scroll, #lock-scroll > viewport {{ background-color: transparent; border: 0; }}
        label, image {{ color: @text; }}
        button {{ outline-color: alpha(@accent, .9); outline-style: solid; outline-width: 2px;
                  outline-offset: 2px; -gtk-outline-radius: 24px; }}
        .mainline-lock-auth {{ background-color: @panel; border-radius: 22px; padding: 18px;
            border: 1px solid alpha(@text, .22);
            box-shadow: inset 0 1px alpha(@text, .16), 0 6px 20px alpha(#000, .35); }}
        .mainline-lock-auth.compact-lock {{ padding: 6px 12px; }}
        #lock-keys button {{ color: @text; background: @panel; border-radius: 6px;
                              min-width: 16px; min-height: 40px; border: 0; padding: 2px; }}
        .compact-lock #lock-keys button {{ min-height: 26px; padding: 2px 0; }}
        .compact-lock #clock-label {{ font-size: 32px; }}
        .compact-lock #date-label {{ font-size: 14px; }}
        .compact-lock #input-field {{ padding: 4px 8px; }}
        .compact-lock #unlock-button {{ padding: 4px 12px; }}
        #keyboard-toggle {{ color: @text; background: @panel; border-radius: 12px; }}
        #unlock-button label {{ color: @on_accent; }}
        #clock-label {{ font-family: Inter, Sans; font-weight: 600; font-size: 64px; }}
        #date-label {{ font-size: 17px; }}
        #input-field {{ border-radius: 12px; border: 1px solid @accent;
                        background: @panel; color: @text; padding: 8px; }}
        #unlock-button {{ border-radius: 12px; background: @accent;
                          color: @on_accent; padding: 7px 18px; }}
        #mobile-lock-mark {{ color: @accent; }}
        #mobile-lock-status label {{ font-size: 15px; }}
        #mobile-lock-bluetooth.connected {{ background: @accent; color: @on_accent;
                                             border-radius: 12px; padding: 2px 6px; }}
        #mobile-lock-clock {{ min-height: 126px; }}
        .desktop-cover #mobile-lock-clock {{ min-height: 148px; }}
        .compact-cover #mobile-lock-clock {{ min-height: 78px; }}
        #mobile-lock-date {{ font-size: 18px; margin: 0 12px; }}
        #mobile-lock-open {{ background: @panel; color: @text; border-radius: 12px;
            border: 1px solid alpha(@text, .22); min-height: 44px; padding: 3px 16px; }}
    """
    if mobile:
        css += MOBILE_LOCK_CSS
        if daylight:
            css += MOBILE_DAYLIGHT_LOCK_CSS
    else:
        css += DESKTOP_LOCK_CSS
        if daylight:
            css += DESKTOP_DAYLIGHT_LOCK_CSS
    return css


def gtk_lock(executable, runtime, wallpaper, colors, language=None, reduce_motion=True, daylight=False,
             mobile=False):
    # Both releases support ext-session-lock and our GTK layout. The loader
    # requires the module's exported major ABI to match the executable.
    version = subprocess.run([executable, "--version"], capture_output=True, text=True, timeout=2)
    major = re.search(r"\bv([45])\.", version.stdout)
    if version.returncode or not major:
        return False
    module_name = "lock-keyboard-4.so" if major[1] == "4" else "lock-keyboard.so"
    layout = Path(__file__).with_name("lock.ui")
    if not layout.is_file():
        layout = Path(__file__).with_name("session") / "lock.ui"
    with tempfile.TemporaryDirectory(dir=runtime, prefix="lock-") as directory:
        style = Path(directory) / "style.css"
        config = Path(directory) / "config.ini"
        style.write_text(gtk_lock_css(colors, daylight=daylight, mobile=mobile))
        config.write_text("[main]\n")
        command = [executable, "--style", str(style),
                   "--config", str(config), "--layout", str(layout),
                   "--time-format", "%H:%M", "--date-format", "%A, %d %B"]
        module = Path(__file__).with_name(module_name)
        if not module.is_file():
            module = Path(__file__).resolve().parents[1] / "ui" / ("mainline-" + module_name)
        if module.is_file():
            command.extend(["--modules", str(module)])
        if wallpaper.is_file():
            command.extend(["--background", str(wallpaper)])
        env = os.environ.copy()
        env["MAINLINE_SHELL_DAYLIGHT_LOCK"] = "1" if daylight else "0"
        env["MAINLINE_SHELL_LOCK_REDUCED_MOTION"] = "1" if reduce_motion else "0"
        if language is not None:
            env["MAINLINE_SHELL_LOCK_LANGUAGE"] = str(language)
        return wait_for_gtk_lock(command, Path(directory) / "locked", env)


def lock():
    require(not android_owns_lock(), "ANDROID_SCREEN_LOCK",
            "Use the Android power button to lock this phone")
    runtime = runtime_directory()
    wallpaper = runtime / "lock-wallpaper.png"
    colors, language, reduce_motion, daylight = lock_preferences()
    native = (os.environ.get("MAINLINE_SHELL_DIRECT") == "1"
              and os.environ.get("MAINLINE_SHELL_ANDROID_PREVIEW") != "1")
    mobile = native and os.environ.get("MAINLINE_SHELL_SESSION_PROFILE") == "mobile"
    desktop = native and not mobile and os.environ.get("MAINLINE_SHELL_DESKTOP") == "1"
    daylight = daylight and (mobile or desktop)
    gtk = shutil.which("gtklock")
    if gtk:
        try:
            if gtk_lock(gtk, runtime, wallpaper, colors, language, reduce_motion, daylight, mobile):
                return {"ok": True, "mode": "desktop", "operation": "lock", "backend": "gtklock"}
        except (OSError, subprocess.SubprocessError):
            pass
    executable = shutil.which("swaylock")
    require(executable, "LOCKER_UNAVAILABLE", "Install gtklock or swaylock to lock the session")
    bg, panel, text, accent, _ = colors
    command = [executable, "--daemonize", "--color", bg, "--inside-color", panel,
               "--text-color", text, "--ring-color", accent]
    if wallpaper.is_file():
        command.extend(["--image", ":" + str(wallpaper), "--scaling", "fill"])
    result = subprocess.run(command, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
    require(result.returncode == 0, "LOCK_FAILED", "The compositor did not accept session locking")
    return {"ok": True, "mode": "desktop", "operation": "lock", "backend": "swaylock"}
