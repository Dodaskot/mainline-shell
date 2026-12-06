#!/bin/sh
# SPDX-License-Identifier: MIT
# Stage the shared Shell components and the selected Wayland session.
set -eu
[ "$#" -ge 1 ] && [ -n "$1" ] && [ "$1" != / ] || { echo "usage: stage.sh ABSOLUTE_STAGING_ROOT [PREFIX] [mobile|mobile-direct|desktop]" >&2; exit 2; }
case "$1" in /*) ;; *) echo "Use an absolute staging root." >&2; exit 2 ;; esac
dest=$1
prefix=${2:-/usr}
profile=${3:-mobile}
case "$prefix" in /*) ;; *) echo "Use an absolute install prefix." >&2; exit 2 ;; esac
case "$profile" in mobile|mobile-direct|desktop) ;; *) echo "Choose a supported session stage." >&2; exit 2 ;; esac
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../.." && pwd)
[ ! -e "$root/ui/font_w7.h" ] || { echo "Refusing to package a build containing the private Windows font." >&2; exit 1; }
lib="$dest$prefix/lib/mainline-shell"
share="$dest$prefix/share"
install -Dm755 "$root/ui/mainline-shell" "$lib/mainline-shell"
install -Dm755 "$root/ui/mainline-shell-unlock" "$lib/mainline-shell-unlock"
install -Dm644 "$root/shell/session/desktop_sleep.py" "$lib/desktop_sleep.py"
install -Dm644 "$root/shell/session/desktop_system_updates.py" "$lib/desktop_system_updates.py"
install -Dm644 "$here/pam/mainline-shell" "$dest/etc/pam.d/mainline-shell"
install -Dm755 "$root/ui/mainline-shell-keyboard" "$lib/mainline-shell-keyboard"
install -Dm755 "$root/ui/mainline-shell-output-modes" "$lib/mainline-shell-output-modes"
install -Dm755 "$root/ui/mainline-shell-audio" "$lib/mainline-shell-audio"
install -Dm755 "$root/ui/mainline-shell-player" "$lib/mainline-shell-player"
install -Dm755 "$root/ui/mainline-shell-glass-gpu" "$lib/glass_gpu"
# The Browser: Chromium's window in the off-screen compositor (web_launch.py, web_session.py).
install -Dm755 "$root/ui/mainline-web-compositor" "$lib/mainline-web-compositor"
for source in "$root"/shell/*.py; do
    [ -f "$source" ] || continue
    install -m644 "$source" "$lib/$(basename "$source")"
done
# This is the existing PTY implementation in explicit desktop mode, shared with recovery.
install -m644 "$root/archive_members.py" "$root/file_types.py" "$lib/"
install -m644 "$root/theme_codec.py" "$lib/theme_codec.py"
install -m644 "$root/terminal.py" "$lib/terminal.py"
install -m644 "$root/operation_lock.py" "$lib/operation_lock.py"
# Mainline Soft Glass icons and the Mainline Luma face: the renderer, the GTK chrome and
# the compositor find them in materials/ beside themselves and register the face per process.
install -d "$lib/materials"
cp -R "$root/ui/materials/." "$lib/materials/"
find "$lib/materials" -type d -exec chmod 755 {} +
find "$lib/materials" -type f -exec chmod 644 {} +
install -m644 "$root/shell/session/desktop_material.py" "$lib/desktop_material.py"
install -Dm755 "$root/shell/session/mainline-shell" "$dest$prefix/bin/mainline-shell"
if [ "$profile" != mobile-direct ]; then
    install -Dm755 "$root/shell/session/mainline-shell-session" "$dest$prefix/bin/mainline-shell-session"
fi
install -m644 "$root/shell/session/keyboard.py" "$lib/keyboard.py"
install -Dm644 "$root/shell/session/mainline-portals.conf" "$share/xdg-desktop-portal/mainline-portals.conf"
# The preview opens the phone's Recovery-style shell in a window. The PC desktop
# lists only desktop applications, so its package does not install that launcher.
if [ "$profile" != desktop ]; then
    install -Dm644 "$root/shell/session/mainline-shell.desktop" "$share/applications/org.dodaskot.MainlineShell.desktop"
fi
if [ "$profile" = desktop ]; then
    install -m755 "$root/compositor/mainline-compositor" "$root/compositor/mainline-desktop-control" \
        "$root/shell/session/mainline-xwayland-launch" "$lib/"
    install -m755 "$root/shell/session/native-session-start" "$lib/native-session-start"
    install -m644 "$root"/shell/session/desktop_*.py "$lib/"
    chmod 755 "$lib/desktop_system_updates.py"
    install -m644 "$root/shell/session/desktop-update-keyring.gpg" "$lib/"
    python3 "$root/shell/session/build_theme_assets.py" "$root/ui" "$lib"
    install -m644 "$root/shell/session/wallpaper-daylight.png" "$lib/"
    install -Dm644 "$root/shell/session/mainline-shell-desktop.desktop" "$share/wayland-sessions/mainline-shell-desktop.desktop"
    install -Dm644 "$root/compositor/LICENSE.tinywl" "$share/licenses/mainline-shell/LICENSE.tinywl"
else
    if [ "$profile" = mobile-direct ]; then
        install -m644 "$root/shell/session/mobile_control.py" "$root/shell/session/mobile_inhibit.py" "$lib/"
    else
        install -m644 "$root/shell/session/navigation.py" "$lib/navigation.py"
    fi
    if [ "$profile" = mobile-direct ]; then
        install -m644 "$root/shell/session/desktop_widgets.py" "$root/shell/session/desktop_state.py" "$lib/"
    else
        install -m755 "$root/shell/session/session-start" "$lib/session-start"
        install -Dm644 "$root/shell/session/sway.conf" "$share/mainline-shell/sway.conf"
        install -Dm644 "$root/shell/session/mainline-shell-session.desktop" "$share/wayland-sessions/mainline-shell.desktop"
    fi
fi
install -Dm644 "$root/shell/session/mainline-shell.svg" "$share/icons/hicolor/scalable/apps/mainline-shell.svg"
install -Dm644 "$root/ui/materials/icons/scalable/svg/browser.svg" "$share/icons/hicolor/scalable/apps/org.dodaskot.MainlineShell.Browser.svg"
greeter="$share/sddm/themes/mainline-shell"
for file in Main.qml Tones.qml Surface.qml LoginButton.qml Backdrop.qml PinPad.qml SignInIcon.qml LockCover.qml StatusRow.qml TouchKeyboard.qml metadata.desktop theme.conf; do
    install -Dm644 "$root/shell/greeter/$file" "$greeter/$file"
done
if command -v cmake >/dev/null && pkg-config --exists Qt6Qml Qt6Concurrent Qt6DBus; then
    (
        greeter_build=$(mktemp -d)
        trap 'rm -rf -- "$greeter_build"' EXIT
        cmake -S "$root/shell/greeter/providers" -B "$greeter_build" -DCMAKE_BUILD_TYPE=Release
        cmake --build "$greeter_build"
        # The target is already inside the staging root, including under make install.
        DESTDIR= cmake --install "$greeter_build" --prefix "$greeter"
        sed -i 's/^SystemStatus=false$/SystemStatus=true/' "$greeter/theme.conf"
    )
fi
licenses="$share/licenses/mainline-shell"
install -Dm644 "$root/LICENSE" "$licenses/LICENSE"
install -m644 "$root/ui/LICENSE" "$licenses/LICENSE.ui"
install -m644 "$root/ui/LICENSE.fonts" "$licenses/LICENSE.fonts"
install -m644 "$root/ui/materials/LICENSE.icons" "$licenses/LICENSE.mainline-soft-glass"
install -m644 "$root/ui/materials/fonts/LICENSE.txt" "$licenses/LICENSE.mainline-luma"
install -m644 "$root/ui/materials/material-provenance.json" "$licenses/material-provenance.json"
# Preserve the complete two alternative notices from the bundled stb_image header.
sed -n '/^This software is available under 2 licenses/,$p' "$root/ui/stb_image.h" > "$licenses/LICENSE.stb_image"
install -m644 "$here/THIRD_PARTY.md" "$licenses/THIRD_PARTY.md"
install -d "$licenses/wayland-protocols"
for source in "$root"/ui/wayland-protocols/*.xml; do
    [ -f "$source" ] || continue
    install -m644 "$source" "$licenses/wayland-protocols/$(basename "$source")"
done
protocols=$(pkg-config --variable=pkgdatadir wayland-protocols)
install -m644 "$protocols/stable/xdg-shell/xdg-shell.xml" "$licenses/wayland-protocols/xdg-shell.xml"
install -m644 "$protocols/stable/presentation-time/presentation-time.xml" "$licenses/wayland-protocols/presentation-time.xml"
install -m644 "$protocols/staging/fractional-scale/fractional-scale-v1.xml" \
    "$protocols/stable/viewporter/viewporter.xml" \
    "$protocols/unstable/linux-dmabuf/linux-dmabuf-unstable-v1.xml" "$licenses/wayland-protocols/"
install -Dm644 "$here/README.md" "$share/doc/mainline-shell/README.md"
for source in "$root"/docs/mainline-shell*.md "$root"/docs/mainline-shell*.json; do
    [ -f "$source" ] || continue
    install -m644 "$source" "$share/doc/mainline-shell/$(basename "$source")"
done
for source in "$root"/ui/*font*provenance.json "$root"/ui/font-provenance.json; do
    [ -f "$source" ] || continue
    install -m644 "$source" "$licenses/$(basename "$source")"
done
if [ "$prefix" != /usr ]; then
    python3 - "$dest" "$prefix" <<'PY'
import pathlib, sys
dest, prefix = sys.argv[1:]
for rel in ('bin/mainline-shell', 'bin/mainline-shell-session', 'share/mainline-shell/sway.conf'):
    path = pathlib.Path(dest + prefix) / rel
    if path.is_file():
        path.write_text(path.read_text().replace('/usr/lib/mainline-shell', prefix + '/lib/mainline-shell').replace('/usr/share/mainline-shell', prefix + '/share/mainline-shell'))
PY
fi
