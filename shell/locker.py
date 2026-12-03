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


DAYLIGHT_LOCK_CSS = """
    /* A safe lock backdrop composed from color, independent of the session scene. */
    window.mainline-daylight-lock {
        background-color: #132849;
        background-image:
            radial-gradient(ellipse at 29% 42%, alpha(#be9acb, .74), transparent 49%),
            radial-gradient(ellipse at 5% 110%, transparent 32%, alpha(#54c6f7, .69) 44%, transparent 54%),
            radial-gradient(ellipse at 88% 12%, alpha(#6bb7c5, .76), transparent 58%),
            linear-gradient(128deg, transparent 37%, alpha(#b4cbe6, .29) 42%,
                transparent 49%, alpha(#61b3d2, .28) 56%, transparent 65%),
            linear-gradient(130deg, #102746 5%, #274777 56%, #162d4d);
        color: #f0f3ff;
    }
    .mainline-daylight-lock label { color: #f0f3ff; }
    .mainline-daylight-lock #desktop-lock-auth-mark,
    .mainline-daylight-lock #desktop-lock-cover #lock-cover-mark { color: #e1d1ff; }
    .mainline-daylight-lock #desktop-lock-auth-clock,
    .mainline-daylight-lock #desktop-lock-cover #mobile-lock-clock {
        font-family: Inter, Sans;
        font-size: 88px;
        font-weight: 300;
        font-feature-settings: "tnum";
        text-shadow: 0 2px 6px alpha(#142541, .5);
    }
    .mainline-daylight-lock #desktop-lock-auth-date,
    .mainline-daylight-lock #desktop-lock-cover #mobile-lock-date {
        font-size: 19px;
        text-shadow: 0 1px 3px alpha(#142541, .6);
    }
    .mainline-daylight-lock #desktop-lock-cover #mobile-lock-open {
        border-color: alpha(#d0d5f7, .62);
        background: alpha(#344876, .68);
    }
    .mainline-daylight-lock #desktop-lock-cover #mobile-lock-open:hover,
    .mainline-daylight-lock #desktop-lock-cover #mobile-lock-open:focus {
        border-color: #e2d4ff;
        background: alpha(#425584, .55);
    }
    .mainline-daylight-lock .desktop-lock-card {
        padding: 20px;
        border: 1px solid alpha(white, .86);
        border-radius: 26px;
        color: #1c1c2e;
        background-color: alpha(#cde7ff, .75);
        background-image: linear-gradient(127deg, alpha(#eedbff, .83),
            alpha(#cde7ff, .25) 53%, alpha(#bdf3da, .66));
        box-shadow: inset 1px 2px 2px alpha(white, .88),
            inset -2px -2px 3px alpha(#f4e3b1, .77),
            inset 1px -2px 5px alpha(#d0a6fb, .76), 0 12px 30px alpha(#101c3d, .43);
    }
    .mainline-daylight-lock .desktop-lock-card label { color: #1c1c2e; font-size: 15px; }
    .mainline-daylight-lock .desktop-lock-card #input-label { color: #494a63; }
    .mainline-daylight-lock .desktop-lock-card #desktop-lock-account label {
        font-size: 17px;
        font-weight: 600;
    }
    .mainline-daylight-lock #desktop-lock-account image {
        color: #4a41e4; background: alpha(#eedbff, .88);
        border: 1px solid alpha(white, .7); border-radius: 12px; padding: 5px;
    }
    .mainline-daylight-lock .desktop-lock-card #input-field,
    .mainline-daylight-lock .desktop-lock-card #unlock-button,
    .mainline-daylight-lock .desktop-lock-card #keyboard-toggle {
        font-size: 15px;
        min-height: 38px;
        padding: 0 12px;
        color: #1c1c2e;
        border: 1px solid alpha(white, .82);
        border-radius: 12px;
        background-image: linear-gradient(173deg, alpha(white, .49), transparent 40%,
            alpha(white, .17));
        box-shadow: inset 0 1px 2px alpha(white, .8),
            inset 0 -1px 2px alpha(#f0f0f9, .8), 0 3px 7px alpha(#465896, .27);
    }
    .mainline-daylight-lock .desktop-lock-card #input-field { background-color: alpha(#eedbff, .74); }
    .mainline-daylight-lock .desktop-lock-card #unlock-button { background-color: #ffe4b3; }
    .mainline-daylight-lock .desktop-lock-card #unlock-button label { color: #1c1c2e; }
    .mainline-daylight-lock .desktop-lock-card #keyboard-toggle { background-color: #baf0f6; }
    .mainline-daylight-lock .desktop-lock-card #input-field image,
    .mainline-daylight-lock .desktop-lock-card #keyboard-toggle image { color: #4a41e4; }
    .mainline-daylight-lock .desktop-lock-card #input-field:focus,
    .mainline-daylight-lock .desktop-lock-card #unlock-button:focus,
    .mainline-daylight-lock .desktop-lock-card #keyboard-toggle:focus {
        border-color: #4a41e4;
    }
    .mainline-daylight-lock .desktop-lock-card #unlock-button:hover { background-color: #fff1d2; }
    .mainline-daylight-lock .desktop-lock-card #keyboard-toggle:hover { background-color: #d3faff; }
    .mainline-daylight-lock .desktop-lock-card #unlock-button:active,
    .mainline-daylight-lock .desktop-lock-card #keyboard-toggle:checked {
        background-color: #cdc7ff;
        box-shadow: inset 0 2px 3px alpha(#554bba, .4);
    }
    .mainline-daylight-lock .desktop-lock-card #unlock-button:disabled,
    .mainline-daylight-lock .desktop-lock-card #input-field:disabled { opacity: .66; }
    .mainline-daylight-lock .desktop-lock-card #lock-keys button {
        color: #1c1c2e; background: alpha(#f5f4ff, .82); padding: 0 1px;
    }
    .mainline-daylight-lock.desktop-lock-touch .desktop-lock-card #input-field,
    .mainline-daylight-lock.desktop-lock-touch .desktop-lock-card #unlock-button,
    .mainline-daylight-lock.desktop-lock-touch .desktop-lock-card #keyboard-toggle {
        min-height: 46px;
    }
    .mainline-daylight-lock.desktop-lock-touch .desktop-lock-card #lock-keys button {
        min-height: 48px;
    }
"""


MOBILE_LOCK_LAYOUT_CSS = """
    .mainline-mobile-lock .mobile-lock-card { padding: 14px; border-radius: 26px; }
    .mainline-mobile-lock .mobile-lock-card label { font-size: 16px; }
    .mainline-mobile-lock .mobile-lock-card #input-label { font-size: 14px; }
    .mainline-mobile-lock #mobile-lock-account { font-size: 19px; font-weight: 600; }
    .mainline-mobile-lock .mobile-lock-card #input-field,
    .mainline-mobile-lock .mobile-lock-card #unlock-button,
    .mainline-mobile-lock .mobile-lock-card #keyboard-toggle {
        min-height: 46px; padding: 0 8px; border-width: 1px;
        border-style: solid; border-radius: 12px; font-size: 16px;
    }
    .mainline-mobile-lock #lock-keys { padding: 6px; border-radius: 18px; }
    .mainline-mobile-lock #lock-keys button {
        font-size: 14px; min-height: 30px; min-width: 0; padding: 0;
        border: 1px solid alpha(currentColor, .18); border-radius: 8px;
    }
    .mainline-mobile-lock.mobile-lock-compact #lock-keys button { min-height: 22px; }
    .mainline-mobile-lock #lock-keys #lock-key-actions button { min-height: 46px; }
    .mainline-mobile-lock #mobile-lock-open { min-height: 48px; }
"""

MOBILE_DAYLIGHT_LOCK_CSS = """
    window.mainline-mobile-daylight-lock {
        background-color: #e2e4fa;
        background-image:
            radial-gradient(ellipse at 118% 100%, alpha(#aee5ef, .62), transparent 54%),
            radial-gradient(ellipse at 96% 28%, transparent 28%, alpha(white, .42) 36%, transparent 46%),
            linear-gradient(150deg, #f6e5f5 3%, #ded7fa 49%, #c4eaf4);
        color: #1c1c2e;
    }
    .mainline-mobile-daylight-lock .mobile-lock-clock-card,
    .mainline-mobile-daylight-lock .mobile-lock-card,
    .mainline-mobile-daylight-lock #lock-keys {
        border: 1px solid alpha(white, .87);
        background-color: alpha(#cde7ff, .69);
        background-image: linear-gradient(125deg, alpha(#eedbff, .75),
            alpha(#cde7ff, .24) 51%, alpha(#bdf3da, .50));
        box-shadow: inset 1px 2px 3px alpha(white, .88),
            inset -2px -2px 4px alpha(#fff2c5, .85),
            inset 1px -2px 4px alpha(#d3a6ff, .64), 0 5px 12px alpha(#5a5b91, .27);
    }
    .mainline-mobile-daylight-lock .mobile-lock-clock-card {
        border-radius: 26px; padding: 12px 16px 16px;
    }
    .mainline-mobile-daylight-lock #mobile-lock-clock { min-height: 88px; }
    .mainline-mobile-daylight-lock #mobile-lock-cover.compact-cover #mobile-lock-clock { min-height: 72px; }
    .mainline-mobile-daylight-lock #mobile-lock-date { font-size: 16px; }
    .mainline-mobile-daylight-lock #mobile-lock-date,
    .mainline-mobile-daylight-lock .mobile-lock-card #input-label { color: #58586e; }
    .mainline-mobile-daylight-lock #lock-cover-mark,
    .mainline-mobile-daylight-lock #mobile-lock-keyboard-icon,
    .mainline-mobile-daylight-lock #input-field image { color: #4a41e4; }
    .mainline-mobile-daylight-lock .mobile-lock-card #input-field,
    .mainline-mobile-daylight-lock .mobile-lock-card #unlock-button,
    .mainline-mobile-daylight-lock .mobile-lock-card #keyboard-toggle,
    .mainline-mobile-daylight-lock #lock-keys button {
        color: #1c1c2e;
        border-color: alpha(white, .85);
        background-image: linear-gradient(171deg, alpha(white, .50), transparent 50%,
            alpha(white, .22));
        box-shadow: inset 0 1px 1px alpha(white, .83),
            inset 0 -1px 2px alpha(#f4f4ff, .86), 0 2px 4px alpha(#555b95, .18);
    }
    .mainline-mobile-daylight-lock .mobile-lock-card #input-field { background-color: #cde7ff; }
    .mainline-mobile-daylight-lock .mobile-lock-card #unlock-button { background-color: #ffe4b3; }
    .mainline-mobile-daylight-lock .mobile-lock-card #unlock-button label { color: #1c1c2e; }
    .mainline-mobile-daylight-lock .mobile-lock-card #keyboard-toggle { background-color: #eedbff; }
    .mainline-mobile-daylight-lock .mobile-lock-card #input-field:focus,
    .mainline-mobile-daylight-lock .mobile-lock-card #unlock-button:focus,
    .mainline-mobile-daylight-lock .mobile-lock-card #keyboard-toggle:focus {
        border-color: #4a41e4;
    }
    .mainline-mobile-daylight-lock .mobile-lock-card #keyboard-toggle:checked {
        background-color: #d6ccff;
    }
    .mainline-mobile-daylight-lock #lock-keys button { background-color: #cde7ff; }
    .mainline-mobile-daylight-lock #lock-keys box:nth-child(2) button { background-color: #eedbff; }
    .mainline-mobile-daylight-lock #lock-keys box:nth-child(3) button { background-color: #bdf3da; }
    .mainline-mobile-daylight-lock #lock-keys box:nth-child(4) button { background-color: #baf0f6; }
    .mainline-mobile-daylight-lock #lock-key-actions button { background-color: #eedbff; }
    .mainline-mobile-daylight-lock #lock-key-actions button:last-child { background-color: #ffd6d9; }
    .mainline-mobile-daylight-lock #lock-keys button:active { background-color: #cbc6fc; }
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


def gtk_lock_css(colors, *, daylight=False, mobile=False):
    bg, panel, text, accent, on_accent = colors
    css = f"""
        window {{ background-color: #{bg}; color: #{text}; }}
        #lock-scroll, #lock-scroll > viewport {{ background-color: transparent; border: 0; }}
        label, image {{ color: #{text}; }}
        .mainline-lock-auth {{ background-color: #{panel}; border-radius: 22px; padding: 18px;
            border: 1px solid alpha(#{text}, .22);
            box-shadow: inset 0 1px alpha(#{text}, .16), 0 6px 20px alpha(#000, .35); }}
        .mainline-lock-auth.compact-lock {{ padding: 6px 12px; }}
        #lock-keys button {{ color: #{text}; background: #{panel}; border-radius: 6px;
                              min-width: 16px; min-height: 40px; border: 0; padding: 2px; }}
        .compact-lock #lock-keys button {{ min-height: 26px; padding: 2px 0; }}
        .compact-lock #clock-label {{ font-size: 32px; }}
        .compact-lock #date-label {{ font-size: 14px; }}
        .compact-lock #input-field {{ padding: 4px 8px; }}
        .compact-lock #unlock-button {{ padding: 4px 12px; }}
        #keyboard-toggle {{ color: #{text}; background: #{panel}; border-radius: 12px; }}
        #unlock-button label {{ color: #{on_accent}; }}
        #clock-label {{ font-family: Inter, Sans; font-weight: 600; font-size: 64px; }}
        #date-label {{ font-size: 17px; }}
        #input-field {{ border-radius: 12px; border: 1px solid #{accent};
                        background: #{panel}; color: #{text}; padding: 8px; }}
        #unlock-button {{ border-radius: 12px; background: #{accent};
                          color: #{on_accent}; padding: 7px 18px; }}
        #mobile-lock-mark {{ color: #{accent}; }}
        #mobile-lock-status label {{ font-size: 15px; }}
        #mobile-lock-bluetooth.connected {{ background: #{accent}; color: #{on_accent};
                                             border-radius: 12px; padding: 2px 6px; }}
        #mobile-lock-clock {{ min-height: 126px; }}
        .desktop-cover #mobile-lock-clock {{ min-height: 148px; }}
        .compact-cover #mobile-lock-clock {{ min-height: 78px; }}
        #mobile-lock-date {{ font-size: 18px; margin: 0 12px; }}
        #mobile-lock-open {{ background: #{panel}; color: #{text}; border-radius: 12px;
            border: 1px solid alpha(#{text}, .22); min-height: 44px; padding: 3px 16px; }}
        #mobile-lock-cover #mobile-lock-open {{ background: transparent; border-color: transparent; }}
        #mobile-lock-open:hover, #mobile-lock-open:focus {{ border-color: #{accent}; }}
        #mobile-lock-cover #mobile-lock-open:focus {{ border-color: #{accent}; }}
    """
    if mobile:
        css += MOBILE_LOCK_LAYOUT_CSS
    if daylight:
        css += MOBILE_DAYLIGHT_LOCK_CSS if mobile else DAYLIGHT_LOCK_CSS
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
