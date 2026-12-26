#!/bin/sh
# SPDX-License-Identifier: MIT
# Run in a second, unmodified arm64 target, with no build dependencies.
set -eu
if [ "${A22X_BUILD_CONTAINER:-0}" != 1 ] || [ ! -f /.dockerenv ] || [ "$(id -u)" -ne 0 ]; then
    echo "CI container only" >&2
    exit 2
fi
[ "$(dpkg --print-architecture)" = arm64 ]
target=${1:?usage: install-test.sh TARGET}
case "$target" in
    debian-13)
        echo "deb http://deb.debian.org/debian trixie-backports main" > /etc/apt/sources.list.d/a22x-extra.list ;;
    ubuntu-26.04) ;;
    *) exit 2 ;;
esac
export DEBIAN_FRONTEND=noninteractive
cd /artifacts/repo
sha256sum --check SHA256SUMS
printf 'deb [trusted=yes] file:/artifacts/repo ./\n' > /etc/apt/sources.list.d/a22x-chain.list
printf 'Package: *\nPin: origin ""\nPin-Priority: 1001\n' > /etc/apt/preferences.d/a22x-chain
apt-get update -qq
set --
while IFS= read -r pkg; do
    # Only the Debian build's Wayland/XKB ABI requirements and PipeWire 1.6
    # come from backports. Keep the rest of the system on the target's default suite.
    case "$target/$pkg" in
        debian-13/libwayland-client0/trixie-backports|\
        debian-13/libwayland-egl1/trixie-backports|\
        debian-13/libwayland-server0/trixie-backports|\
        debian-13/libxkbregistry0/trixie-backports|\
        debian-13/libxkbcommon0/trixie-backports|\
        debian-13/pipewire/trixie-backports|\
        debian-13/pipewire-bin/trixie-backports|\
        debian-13/pipewire-pulse/trixie-backports|\
        debian-13/pipewire-alsa/trixie-backports|\
        debian-13/pipewire-audio/trixie-backports|\
        debian-13/libpipewire-0.3-0t64/trixie-backports|\
        debian-13/libpipewire-0.3-modules/trixie-backports|\
        debian-13/libspa-0.2-modules/trixie-backports|\
        debian-13/libspa-0.2-bluetooth/trixie-backports|\
        debian-13/wireplumber/trixie-backports|\
        debian-13/libwireplumber-0.5-0/trixie-backports|\
        debian-13/libxkbcommon-x11-0/trixie-backports) ;;
        *) case "$pkg" in [a-z0-9]*) ;; *) exit 2 ;; esac
           case "$pkg" in *[!a-z0-9+.-]*) exit 2 ;; esac ;;
    esac
    set -- "$@" "$pkg"
done < /artifacts/install.list
[ "$#" -gt 0 ]
apt-get -y --no-install-recommends --no-remove install "$@"
apt-get check
[ -z "$(dpkg --audit)" ]
for pkg do
    entry=$(dpkg-query --show -f='${db:Status-Status} ${Version}' "${pkg%/*}")
    case "$pkg:$entry" in
        */trixie-backports:"installed "*~bpo13+*) echo "$pkg $entry" ;;
        *:"installed "*+a22x*~"$(echo "$target" | tr -d -)") echo "$pkg $entry" ;;
        *) echo "Unexpected package: $pkg $entry" >&2; exit 1 ;;
    esac
done
# No graphical session or system bus is required for these checks.
for pkg in phosh gnome-calls chatty phosh-mobile-settings xdg-desktop-portal-phosh gnome-control-center; do
    dpkg-query -L "$pkg" > /tmp/paths
    count=0
    while IFS= read -r path; do
        case "$path" in /usr/bin/*|/usr/libexec/*) ;; *) continue ;; esac
        [ -f "$path" ] || continue
        [ -x "$path" ] || continue
        [ "$(od -An -tx1 -N4 "$path" | tr -d ' ')" = 7f454c46 ] || continue
        ldd "$path" > /tmp/libs
        if grep 'not found' /tmp/libs; then exit 1; fi
        count=$((count + 1))
    done < /tmp/paths
    [ "$count" -gt 0 ] || { echo "No executable checked for $pkg" >&2; exit 1; }
done
if [ "$target" = debian-13 ]; then
    # Keep XMPP available after a trixie Chatty upgrade. Do not start a client
    # or access an account during the install check.
    dpkg-query -W -f='${db:Status-Status}\n' libpurple0t64 | grep -qx installed
    ldd /usr/bin/chatty > /tmp/chatty-libs
    grep -F 'libpurple.so.0 =>' /tmp/chatty-libs
    grep -F 'libjabber.so.0 =>' /tmp/chatty-libs
    [ -s /usr/lib/aarch64-linux-gnu/purple-2/libxmpp.so ]
fi
# The packages beside them: what they load must be there.
for file in /usr/lib/a22x-wifi-voice/a22x-wifi-voice /usr/bin/a22x-alarm /usr/lib/a22x/spa-0.2/bluez5/libspa-bluez5.so; do
    [ -f "$file" ] || { echo "Missing $file" >&2; exit 1; }
    ldd "$file" > /tmp/libs
    if grep 'not found' /tmp/libs; then exit 1; fi
done
# The headset plugin stands down when PipeWire is another version than the one it was built for.
[ "$(cat /usr/lib/a22x/spa-0.2/soversion)" = "$(readlink -f /usr/lib/aarch64-linux-gnu/libpipewire-0.3.so.0 | sed 's/.*libpipewire-0\.3\.so\.//')" ]
for lib in libpulse-simple.so.0 libopencore-amrnb.so.0 libopencore-amrwb.so.0; do
    ldconfig -p | grep -Fq "$lib" || { echo "Missing $lib" >&2; exit 1; }
done
# Chatty ships the SIM contacts helper and starts it with the session.
helper=$(dpkg-query -L chatty | grep -E '/chatty-sim-contacts$')
[ -x "$helper" ]
ldd "$helper" > /tmp/helper-libs
if grep 'not found' /tmp/helper-libs; then exit 1; fi
grep -Fx "Exec=$helper" /etc/xdg/autostart/sm.puri.Chatty-sim-contacts.desktop
# libglib2.0-0t64 ships the trigger under the multiarch directory. A
# runtime-only image can lack the /usr/bin link from development packages.
compiler=/usr/lib/aarch64-linux-gnu/glib-2.0/glib-compile-schemas
[ -x "$compiler" ] || { echo "Missing GLib runtime tool: $compiler" >&2; exit 1; }
"$compiler" --strict --dry-run /usr/share/glib-2.0/schemas
echo "UI CLEAN INSTALL OK $target"
