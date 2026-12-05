#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
[ "$#" -eq 2 ] || { echo "Usage: $0 PRIVATE_SYSROOT NEW_BUILD_DIRECTORY" >&2; exit 2; }
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../../.." && pwd)
private=$(realpath "$1")
mkdir "$2"
work=$(realpath "$2")
python3 "$here/build-receipt.py" source "$root" >&2
if [ -f "$root/SOURCE_MANIFEST.json" ]; then
    build="$work/source"
    cp -R "$root" "$build"
else
    archive=$(python3 "$here/../source-archive.py" "$work")
    tar -xf "$archive" -C "$work"
    build="$work/$(basename "$archive" .tar.xz)"
fi
python3 "$here/build-receipt.py" source "$build" >&2
protocols=${MOBILE_WAYLAND_PROTOCOLS:-$(pkg-config --variable=pkgdatadir wayland-protocols)}
triplet=lib/aarch64-linux-gnu
jobs=${BUILD_JOBS:-4}
make -C "$build/ui" wayland-clean >&2
make -C "$build/ui" -j "$jobs" wayland CC="${CC:-cc}" WAYLAND_PROTOCOLS="$protocols" >&2
rm -rf -- "$build/compositor/.protocols"
make -C "$build/compositor" clean >&2
PKG_CONFIG_PATH="$private/usr/$triplet/pkgconfig:$private/usr/share/pkgconfig" \
    make -C "$build/compositor" -j "$jobs" mainline-compositor CFLAGS=-O2 COMPOSITOR_ACCESSIBILITY=0 \
    CC="${MOBILE_COMPOSITOR_CC:-${CC:-cc}}" PKG_CONFIG="${MOBILE_COMPOSITOR_PKG_CONFIG:-pkg-config}" \
    WAYLAND_SCANNER="${MOBILE_COMPOSITOR_SCANNER:-$private/usr/bin/wayland-scanner}" \
    LDFLAGS="-Wl,-rpath-link,$private/usr/$triplet -Wl,--disable-new-dtags,-z,origin,-rpath,'\$\$ORIGIN/compositor-libs'" >&2
artifacts="$work/binaries"
mkdir "$artifacts"
cp "$build/ui/mainline-shell" "$build/ui/mainline-shell-keyboard" "$build/ui/mainline-shell-output-modes" \
    "$build/ui/mainline-shell-audio" "$build/ui/mainline-shell-player" "$build/ui/mainline-shell-glass-gpu" \
    "$build/ui/mainline-lock-keyboard.so" "$build/ui/mainline-lock-keyboard-4.so" \
    "$build/compositor/mainline-compositor" "$protocols/stable/xdg-shell/xdg-shell.xml" \
    "$protocols/stable/presentation-time/presentation-time.xml" \
    "$protocols/staging/fractional-scale/fractional-scale-v1.xml" \
    "$protocols/stable/viewporter/viewporter.xml" "$artifacts/"
python3 "$here/build-receipt.py" record "$build" "$artifacts" >&2
python3 "$here/build-receipt.py" verify "$root" "$artifacts" >&2
printf '%s\n' "$artifacts"
