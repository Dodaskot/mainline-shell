#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
[ "$#" -eq 4 ] || {
    echo "Usage: $0 PRIVATE_SYSROOT DOWNLOAD_DIRECTORY OUTPUT_DIRECTORY BUILT_ARTIFACTS" >&2
    exit 2
}
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../../.." && pwd)
private=$(realpath "$1")
inputs=$(realpath "$2")
mkdir -p "$3"
out=$(realpath "$3")
artifacts=$(realpath "$4")
export LC_ALL=C
umask 022
for asset in font_w7.h app_icons_data.h; do
    [ ! -e "$root/ui/$asset" ] && [ ! -L "$root/ui/$asset" ] || {
        echo "Remove the generated private asset before packaging: ui/$asset" >&2
        exit 1
    }
done
"$here/fetch-sources.sh" "$inputs" >&2
package=mainline-shell-mobile-native
version="$(cat "$here/../VERSION")-41.5"
stage=$(mktemp -d)
work=$(mktemp -d)
trap 'rm -rf -- "$stage" "$work"' EXIT
trap 'exit 1' HUP INT TERM
# Validate the private copies that will be installed below.
cp -R "$artifacts" "$work/artifacts"
artifacts="$work/artifacts"
source_info=$(python3 "$here/build-receipt.py" verify "$root" "$artifacts")
revision=${source_info%% *}
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-${source_info#* }}
lib="$stage/usr/lib/$package"
libs="$lib/compositor-libs"
doc="$stage/usr/share/doc/$package"
licenses="$doc/third-party"
install -d "$stage/DEBIAN" "$libs" "$licenses/wayland-protocols"

for part in mainline-shell mainline-shell-keyboard mainline-shell-output-modes mainline-shell-player mainline-shell-unlock mainline-shell-audio mainline-web-compositor; do
    install -m755 "$artifacts/$part" "$lib/$part"
done
install -m755 "$artifacts/mainline-shell-glass-gpu" "$lib/glass_gpu"
install -Dm644 "$here/../pam/mainline-shell" "$stage/etc/pam.d/mainline-shell"
printf '/etc/pam.d/mainline-shell\n' > "$stage/DEBIAN/conffiles"
install -m644 "$root/shell/session/desktop_sleep.py" "$lib/desktop_sleep.py"
install -m644 "$root/shell/session/desktop_system_updates.py" "$lib/desktop_system_updates.py"
install -m755 "$artifacts/mainline-compositor" "$root/shell/session/mobile-session-start" "$lib/"
install -m644 "$root"/shell/*.py "$root"/archive_members.py "$root"/file_types.py \
    "$root"/theme_codec.py "$root"/terminal.py "$root"/operation_lock.py "$lib/"
install -m644 "$root/shell/session/keyboard.py" "$root/shell/session/mobile_control.py" "$root/shell/session/mobile_inhibit.py" "$lib/"
install -m644 "$root/shell/session/desktop_widgets.py" \
    "$root/shell/session/desktop_state.py" "$root/shell/session/desktop_material.py" "$lib/"
# Mainline Soft Glass icons and Mainline Luma: found in materials/ beside the Shell's library.
install -d "$lib/materials"
cp -R "$root/ui/materials/." "$lib/materials/"
find "$lib/materials" -type d -exec chmod 755 {} +
find "$lib/materials" -type f -exec chmod 644 {} +
install -Dm644 "$root/ui/materials/icons/scalable/svg/browser.svg" \
    "$stage/usr/share/icons/hicolor/scalable/apps/org.dodaskot.MainlineShell.Browser.svg"
python3 "$root/shell/session/build_theme_assets.py" --terminal-only "$root/ui" "$lib"
install -d "$stage/usr/bin" "$stage/usr/share/wayland-sessions"
sed -e "s|/usr/lib/mainline-shell|/usr/lib/$package|g" -e "s/mainline-shell-mobile \[/$package [/g" \
    "$root/shell/session/mainline-shell-mobile" > "$stage/usr/bin/$package"
chmod 0755 "$stage/usr/bin/$package"
sed -e "s/^Exec=.*/Exec=\/usr\/bin\/$package/" -e "s/^TryExec=.*/TryExec=\/usr\/bin\/$package/" \
    "$root/shell/session/mainline-shell-mobile.desktop" > "$stage/usr/share/wayland-sessions/$package.desktop"

# Use SONAMEs as basenames. Only the compositor has a search path for these libraries.
libpath=usr/lib/aarch64-linux-gnu
install -m644 "$private/$libpath/libwlroots-0.20.so" "$libs/libwlroots-0.20.so"
install -m644 "$private/$libpath/libdrm.so.2.134.0" "$libs/libdrm.so.2"
install -m644 "$private/$libpath/libpixman-1.so.0.46.4" "$libs/libpixman-1.so.0"
for deb in "$inputs"/libwayland-client0_1.26.0-1~bpo13+1_arm64.deb \
           "$inputs"/libwayland-server0_1.26.0-1~bpo13+1_arm64.deb \
           "$inputs"/libxkbcommon0_1.13.1-1~bpo13+1_arm64.deb; do
    dpkg-deb -x "$deb" "$work"
    name=${deb##*/}
    name=${name%%_*}
    install -m644 "$work/usr/share/doc/$name/copyright" "$licenses/$name.copyright"
done
for soname in libwayland-client.so.0 libwayland-server.so.0 libxkbcommon.so.0; do
    install -m644 "$work/$libpath/$soname" "$libs/$soname"
done

for binary in "$lib"/mainline-shell* "$lib/mainline-compositor" "$lib/glass_gpu" "$libs"/*; do
    readelf -h "$binary" | grep -Eq 'Machine:[[:space:]]+AArch64$'
    tags=$(readelf -d "$binary")
    case "$binary" in
        "$lib/mainline-compositor")
            printf '%s\n' "$tags" | grep -F '(RPATH)' | grep -Fq '[$ORIGIN/compositor-libs]'
            if printf '%s\n' "$tags" | grep -q '(RUNPATH)'; then
                echo "The compositor needs a transitive RPATH." >&2; exit 1
            fi
            ;;
        *)
            if printf '%s\n' "$tags" | grep -Eq '\((RPATH|RUNPATH)\)'; then
                echo "Unexpected search path in $binary" >&2; exit 1
            fi
            ;;
    esac
    case "$binary" in
        "$libs/"*) printf '%s\n' "$tags" | grep -F '(SONAME)' | grep -Fq "[${binary##*/}]" ;;
    esac
done

install -m644 "$root/LICENSE" "$doc/copyright"
install -m644 "$root/ui/LICENSE" "$licenses/LICENSE.ui"
install -m644 "$root/ui/LICENSE.fonts" "$licenses/LICENSE.fonts"
install -m644 "$root/compositor/LICENSE.tinywl" "$licenses/LICENSE.tinywl"
install -m644 "$root/ui/materials/LICENSE.icons" "$licenses/LICENSE.mainline-soft-glass"
install -m644 "$root/ui/materials/fonts/LICENSE.txt" "$licenses/LICENSE.mainline-luma"
install -m644 "$root/ui/materials/material-provenance.json" "$licenses/material-provenance.json"
install -m644 "$here/sources.sha256" "$licenses/"
sed '/^System libraries, Mesa and Sway /,$d' "$here/../THIRD_PARTY.md" > "$licenses/THIRD_PARTY.md"
sed -n '/^This software is available under 2 licenses/,$p' "$root/ui/stb_image.h" > "$licenses/LICENSE.stb_image"
install -m644 "$root/ui/wayland-protocols/"*.xml "$artifacts/xdg-shell.xml" \
    "$artifacts/presentation-time.xml" "$artifacts/fractional-scale-v1.xml" \
    "$artifacts/viewporter.xml" "$licenses/wayland-protocols/"
tar -xOf "$inputs/libdrm_2.4.134-3.debian.tar.xz" debian/copyright > "$licenses/libdrm.copyright"
tar --wildcards -xOf "$inputs/pixman_0.46.4.orig.tar.gz" '*/COPYING' > "$licenses/pixman.copyright"
tar -xOf "$inputs/wlroots_0.20.2.orig.tar.bz2" wlroots-0.20.2/LICENSE > "$licenses/wlroots.copyright"
install -m644 "$here/README.md" "$artifacts/build-receipt.json" "$doc/"
printf '%s\n' "$revision" > "$doc/source.rev"
(cd "$libs" && sha256sum ./*.so* > "$doc/private-libraries.sha256")

installed_size=$(du --apparent-size --block-size=1024 -s "$stage/usr" | cut -f1)
sed "s/@VERSION@/$version/g" "$here/control.in" > "$stage/DEBIAN/control"
printf 'Installed-Size: %s\n' "$installed_size" >> "$stage/DEBIAN/control"
(cd "$stage" && find usr -type f -print0 | sort -z | xargs -0 md5sum > DEBIAN/md5sums)
find "$stage" -exec touch -h -d "@$SOURCE_DATE_EPOCH" {} +
chmod 0755 "$stage"
artifact="$out/${package}_${version}_arm64.deb"
dpkg-deb --root-owner-group --uniform-compression -Zxz -z6 --threads-max=1 --build "$stage" "$work/package.deb" >&2
install -m644 "$work/package.deb" "$artifact"
printf '%s\n' "$artifact"
