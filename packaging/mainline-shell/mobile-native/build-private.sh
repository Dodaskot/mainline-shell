#!/bin/sh
# SPDX-License-Identifier: MIT
# Build the compositor libraries in an unprivileged Debian 13 ARM64 build directory.
set -eu
[ "$#" -eq 2 ] || { echo "Usage: $0 DOWNLOAD_DIRECTORY NEW_BUILD_DIRECTORY" >&2; exit 2; }
[ "$(dpkg --print-architecture)" = arm64 ] && [ "$(uname -m)" = aarch64 ] || {
    echo "Build the private libraries under Debian 13 ARM64." >&2
    exit 1
}
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
"$here/fetch-sources.sh" "$1"
inputs=$(realpath "$1")
mkdir "$2"
cd "$2"
root=$PWD/root
triplet=lib/aarch64-linux-gnu
mkdir -p "$root" src
for deb in "$inputs"/*.deb; do
    name=${deb##*/}
    if awk -v suffix="/$name" 'substr($2, length($2)-length(suffix)+1) == suffix { found=1 } END { exit !found }' "$here/sources.sha256"; then
        dpkg-deb -x "$deb" "$root"
    fi
done
for pc in "$root/usr/$triplet"/pkgconfig/*.pc "$root/usr/share/pkgconfig"/*.pc; do
    sed -i "s|^prefix=/usr\$|prefix=$root/usr|" "$pc"
done
export PKG_CONFIG_PATH="$root/usr/$triplet/pkgconfig:$root/usr/share/pkgconfig"
export PATH="$root/usr/bin:$PATH"
export LDFLAGS="-Wl,-rpath-link,$root/usr/$triplet"
for source in libdrm_2.4.134.orig.tar.xz pixman_0.46.4.orig.tar.gz wlroots_0.20.2.orig.tar.bz2; do
    dir=${source%%_*}
    mkdir "src/$dir"
    tar -xf "$inputs/$source" -C "src/$dir" --strip-components=1
done
meson setup libdrm src/libdrm --prefix "$root/usr" --libdir "$triplet" --wrap-mode nodownload \
    --buildtype release -Dauto_features=disabled -Dudev=true -Dtests=false
meson compile -C libdrm
meson install -C libdrm --no-rebuild
meson setup pixman src/pixman --prefix "$root/usr" --libdir "$triplet" --wrap-mode nodownload \
    --buildtype release -Dauto_features=disabled -Da64-neon=enabled -Dgnu-inline-asm=enabled -Dtls=enabled
meson compile -C pixman
meson install -C pixman --no-rebuild
meson setup wlroots src/wlroots --prefix "$root/usr" --libdir "$triplet" --wrap-mode nodownload \
    --buildtype release -Dauto_features=disabled -Dallocators=gbm -Dbackends=drm,libinput \
    -Dexamples=false -Drenderers=gles2 -Dsession=enabled -Dxwayland=disabled
meson compile -C wlroots
meson install -C wlroots --no-rebuild
