#!/bin/bash
# SPDX-License-Identifier: MIT
# CI-only: extras.sh TARGET REPO REVISION. The packages beside the phone programs, as the system's own kind:
#   a22x-wifi-voice, a22x-alarm   the very programs of the Arch Linux ARM set phone-ui-a22x2, which need only glibc
#                                 2.39 and D-Bus. Their source: a22x-mainline, modem/services/wifi-voice; ../extra/a22x-alarm
#   a22x-pipewire-bluez5          built for this system's PipeWire where it is 1.6 (Debian 13: from trixie-backports, which the set brings)
# Prints one line for each package: name version arch.
set -euo pipefail
[[ ${A22X_BUILD_CONTAINER:-} == 1 && -f /.dockerenv && $(id -u) == 0 && $(uname -m) == aarch64 ]] || { echo "CI container only" >&2; exit 2; }
target=$1 repo=$2 rev=$3
here=$(cd "$(dirname "$0")" && pwd) extra=$(cd "$(dirname "$0")/../extra/a22x-pipewire-bluez5" && pwd)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT; cd "$work"
SET=https://github.com/Dodaskot/mainline-recovery/releases/download/phone-ui-a22x2/a22x-ui-archlinuxarm.tar
SET_SHA=246f0275939e565571ef175309d8727ca8cfd08d5e19e34d4c8e9ffe581f6bf3
declare -A PW=([1.6.2]=2014c187fccdd6d245585be4eda7dabd781dcddd921604c40ab015bba6cb042d
    [1.6.9]=dbc3624cf71215c26a22fc98f6f71f7b8599f5f6b415eab4a5c90ca96c170c7c
    [1.6.12]=73dd5d5c7e67993d33de0930df5189bd5cb8883d8e3c81ab7866b1370f029eb3)
get() { curl -fsSL --retry 4 -o "$3" "$1"; echo "$2  $3" | sha256sum -c --quiet; }
case "$target" in
debian-13|ubuntu-26.04)
    family=deb lib=/usr/lib/aarch64-linux-gnu
    apt-get install -y --no-install-recommends curl xz-utils zstd dpkg-dev binutils >&2 ;;
fedora-45)
    family=rpm lib=/usr/lib64
    dnf -y install curl xz zstd tar rpm-build binutils findutils >&2 ;;
*) exit 2 ;;
esac

get "$SET" "$SET_SHA" set.tar >&2
tar -xf set.tar
for name in a22x-wifi-voice a22x-alarm; do
    f=$(ls a22x-ui-archlinuxarm/repo/$name-*.pkg.tar.*); mkdir "$name"
    case "$f" in *.zst) zstd -qdc "$f" ;; *) xz -dc "$f" ;; esac | tar -xf - -C "$name" usr
done

# Build and install the plugin for the PipeWire which is here.
plugin() {
    local v src own=/usr/lib/a22x/spa-0.2 d=$work/a22x-pipewire-bluez5
    v=$(pkg-config --modversion libpipewire-0.3)
    [[ -n ${PW[$v]:-} ]] || { echo "no headset plugin: PipeWire $v is not known here" >&2; return 1; }
    for x in "$v" 1.6.12; do
        [[ -d pw-$x ]] || { get "https://codeload.github.com/PipeWire/pipewire/tar.gz/refs/tags/$x" "${PW[$x]}" "$x.tar.gz"
            mkdir "pw-$x"; tar -xf "$x.tar.gz" -C "pw-$x" --strip-components=1; }
    done
    src=pw-$v
    # The patches were made for the ModemManager part of 1.6.12.
    [[ $v == 1.6.12 ]] || cp pw-1.6.12/spa/plugins/bluez5/modemmanager.[ch] "$src/spa/plugins/bluez5/"
    for p in 0001-bluez5-calls-of-all-modems-and-redial 0002-bluez5-announce-profiles-again; do
        patch --batch --forward -d "$src" -p1 -i "$extra/$p.patch"
    done
    # shellcheck disable=SC2046
    meson setup pwb "$src" --prefix=/usr --libdir="${lib#/usr/}" --buildtype=release $(sh "$extra/meson-args.sh" "$src/meson_options.txt")
    ninja -C pwb spa/plugins/bluez5/libspa-bluez5.so
    install -Dm755 pwb/spa/plugins/bluez5/libspa-bluez5.so -t "$d$own/bluez5"
    strip --strip-unneeded "$d$own/bluez5/libspa-bluez5.so"
    readlink -f "$lib/libpipewire-0.3.so.0" | sed 's/.*libpipewire-0\.3\.so\.//' > "$d$own/soversion"
    grep -Eqx '0\.[0-9]+\.[0-9]+' "$d$own/soversion"
    (cd "$d$own" && sha256sum bluez5/libspa-bluez5.so > SHA256SUMS)
    for f in a22x-wireplumber a22x-bluez5.service.conf; do
        sed -e "s#@OWN@#$own#; s#@SPA@#$lib/spa-0.2#; s#@LIBEXEC@#/usr/lib/a22x#; s#@LIB@#$lib#" "$extra/$f" > "$f.out"
    done
    install -Dm755 a22x-wireplumber.out "$d/usr/lib/a22x/a22x-wireplumber"
    install -Dm644 a22x-bluez5.service.conf.out "$d/usr/lib/systemd/user/wireplumber.service.d/a22x-bluez5.conf"
    install -Dm644 "$extra/60-a22x-hfp.conf" -t "$d/usr/share/wireplumber/wireplumber.conf.d"
    install -Dm644 "$extra/60-a22x-ring.conf" -t "$d/usr/share/pipewire/pipewire-pulse.conf.d"
    install -Dm644 "$src/COPYING" -t "$d/usr/share/licenses/a22x-pipewire-bluez5"
    plugin_version=$v
}
plugin_version=
if [[ $family == deb ]]; then
    pw=(libpipewire-0.3-dev)
    [[ $target != debian-13 ]] || pw=({libpipewire-0.3-dev,libpipewire-0.3-0t64,libspa-0.2-dev,libspa-0.2-modules}/trixie-backports)
    apt-get install -y --no-install-recommends meson pkg-config gcc g++ patch python3 "${pw[@]}" libbluetooth-dev \
        liblc3-dev libsbc-dev libdbus-1-dev libglib2.0-dev libmm-glib-dev libusb-1.0-0-dev >&2
else
    dnf -y install meson gcc gcc-c++ patch python3 pipewire-devel bluez-libs-devel liblc3-devel sbc-devel dbus-devel glib2-devel \
        ModemManager-glib-devel libusb1-devel >&2
fi
plugin >&2

pack() { # NAME VERSION DEPENDS LICENCE DESCRIPTION
    local name=$1 version=$2 deps=$3 licence=$4 text=$5 d=$work/$1
    if [[ $family == deb ]]; then
        version="$version-1+a22x$rev~${target//-/}"
        mkdir "$d/DEBIAN"
        printf '%s\n' "Package: $name" "Version: $version" "Architecture: arm64" "Maintainer: Dodaskot <Dodaskot@users.noreply.github.com>" \
            "Installed-Size: $(du -sk "$d/usr" | cut -f1)" "Depends: $deps" "Section: comm" "Priority: optional" "Description: $text" \
            " Part of the phone programs for the Samsung Galaxy A22 5G. $licence." > "$d/DEBIAN/control"
        find "$d" -type d -exec chmod 755 {} +
        dpkg-deb --root-owner-group -Zxz --build "$d" "$repo/${name}_${version}_arm64.deb" >&2
        echo "$name $version arm64"
    else
        version="$version-1.fc45.a22x$rev"; mkdir -p top/SOURCES top/SPECS
        tar -C "$d" -cf "top/SOURCES/$name.tar" usr
        { printf '%s\n' "Name: $name" "Version: ${version%%-*}" "Release: ${version#*-}" "Summary: $text" "License: $licence" "Source0: $name.tar" \
            "AutoReqProv: no" "Requires: $deps" '%global debug_package %{nil}' '%global __os_install_post %{nil}' '%description' "$text" '%prep' '%build' '%install' \
            'mkdir -p %{buildroot}' "tar -C %{buildroot} -xf %{SOURCE0}" '%files'
          (cd "$d"; find usr -type f -o -type l) | sed 's#^#/#'; } > "top/SPECS/$name.spec"
        rpmbuild -bb --define "_topdir $PWD/top" "top/SPECS/$name.spec" >&2
        cp top/RPMS/aarch64/"$name"-*.rpm "$repo/"
        echo "$name $version aarch64"
    fi
}
if [[ $family == deb ]]; then
    pack a22x-wifi-voice 0.7.9 "libc6 (>= 2.39), libgcc-s1, libpulse0, libopencore-amrnb0, libopencore-amrwb0" "GPL-2.0-or-later and Apache-2.0" "Sound of calls over Wi-Fi for the A22x modem service"
    pack a22x-alarm 0.1.0 "libc6 (>= 2.39), libgcc-s1, libdbus-1-3, gnome-clocks, dconf-gsettings-backend, pipewire-bin, wireplumber" "GPL-2.0-or-later" "Rings the alarms of GNOME Clocks, also out of the phone's sleep"
    pack a22x-pipewire-bluez5 "$plugin_version" "pipewire, wireplumber, libspa-0.2-bluetooth, libbluetooth3, liblc3-1, libsbc1, libdbus-1-3, libglib2.0-0t64, libusb-1.0-0" "MIT" "Call buttons of Bluetooth headsets for ModemManager phones"
else
    pack a22x-wifi-voice 0.7.9 "glibc >= 2.39, libgcc, pulseaudio-libs, opencore-amr" "GPL-2.0-or-later AND Apache-2.0" "Sound of calls over Wi-Fi for the A22x modem service"
    pack a22x-alarm 0.1.0 "glibc >= 2.39, libgcc, dbus-libs, gnome-clocks, dconf, glib2, pipewire-utils, wireplumber" "GPL-2.0-or-later" "Rings the alarms of GNOME Clocks, also out of the phone's sleep"
    pack a22x-pipewire-bluez5 "$plugin_version" "pipewire, wireplumber, bluez-libs, liblc3, sbc, dbus-libs, glib2, libusb1" "MIT" "Call buttons of Bluetooth headsets for ModemManager phones"
fi
