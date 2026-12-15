#!/bin/sh
# SPDX-License-Identifier: MIT
# CI-only: build and install-test the A22x packages natively inside the target distro container.
# /src is mounted read-only, /out is the artifact directory.
set -eu
[ "${A22X_BUILD_CONTAINER:-0}" = 1 ] && [ -f /.dockerenv ] && [ "$(id -u)" -eq 0 ] || {
    echo "Runs only in the CI build container." >&2; exit 2; }
target=${1:?usage: container-build.sh TARGET}
[ "$(uname -m)" = aarch64 ] || { echo "arm64 targets only" >&2; exit 2; }
. /etc/os-release
src=/src/packaging/a22x/modem-userspace
ver=$(cat "$src/VERSION")
work=/build/a22x; rm -rf "$work"; mkdir -p "$work" "/out/$target"
case "$ID" in
debian|ubuntu|mobian)
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq -o Acquire::Retries=3
    apt-get install -y --no-install-recommends build-essential pkg-config libpipewire-0.3-dev libasound2-dev \
        libsamplerate0-dev dpkg-dev python3 ca-certificates file
    fam=deb ;;
fedora)
    dnf -y install gcc make pkgconf-pkg-config pipewire-devel alsa-lib-devel libsamplerate-devel rpm-build python3 file
    fam=rpm ;;
arch|archarm|manjaro|manjaro-arm)
    pacman-key --init >/dev/null 2>&1 || true
    pacman-key --populate archlinuxarm >/dev/null 2>&1 || true
    [ "$ID" = arch ] || pacman-key --populate manjaro manjaro-arm >/dev/null 2>&1 || true
    sed -i 's/^#\?DisableSandbox.*//; /^\[options\]/a DisableSandbox' /etc/pacman.conf 2>/dev/null || true
    pacman -Syu --noconfirm --needed base-devel pipewire alsa-lib libsamplerate sbc python python-gobject file
    fam=pacman ;;
*) echo "unsupported $ID" >&2; exit 2 ;;
esac

# 1. stage the tree and compile the HFP bridge against this distro's libraries
stage=$work/stage; mkdir -p "$stage"; cp -a "$src/root-usr" "$stage/usr"
b=$stage/usr/lib/a22x/libexec/a22x-hfp; mkdir -p "$b"
cc -std=gnu11 -O2 -Wall -Wextra -Werror -D_FORTIFY_SOURCE=2 -fstack-protector-strong -fPIE -pie \
   $(pkg-config --cflags libpipewire-0.3 alsa samplerate) "$src"/hfp-bridge/*.c -o "$b/a22x-hfp-bridge" \
   $(pkg-config --libs libpipewire-0.3 alsa samplerate) -lm -ldl -lpthread
find "$stage" -type d -exec chmod 755 {} +

# 2. native package
case "$fam" in
deb)
    case "$ID-$VERSION_ID" in
      ubuntu-24.04|ubuntu-26.04|debian-13|mobian-13) t64=t64 ;; *) t64= ;; esac
    mkdir -p "$stage/DEBIAN"
    cat > "$stage/DEBIAN/control" <<CTL
Package: a22x-modem-userspace
Version: ${ver}-1~${ID}${VERSION_ID:-}
Architecture: arm64
Maintainer: Dodaskot
Installed-Size: $(du -sk "$stage/usr" | cut -f1)
Depends: python3 (>= 3.11), python3-gi, gir1.2-glib-2.0, network-manager, systemd, libasound2${t64} | libasound2, libsbc1, libsamplerate0, libpipewire-0.3-0${t64} | libpipewire-0.3-0
Section: comm
Priority: optional
Description: A22x (SM-A226B) dual-SIM modem userspace
 Per-SIM ModemManager-compatible API, automatic SIM2 start, HFP over BTCVSD, oFono adapter.
CTL
    printf '#!/bin/sh\nset -e\nif [ "$1" = configure ]; then systemd-sysusers a22x-modem.conf || true; [ -d /run/systemd/system ] && systemctl daemon-reload || true; fi\n' > "$stage/DEBIAN/postinst"
    chmod 755 "$stage/DEBIAN" "$stage/DEBIAN/postinst"
    pkg="/out/$target/a22x-modem-userspace_${ver}-1~${ID}${VERSION_ID:-}_arm64.deb"
    dpkg-deb --root-owner-group -Zxz --build "$stage" "$pkg"
    apt-get install -y --no-install-recommends "$pkg" ;;
rpm)
    top=$work/rpm; mkdir -p "$top/SOURCES" "$top/SPECS"
    tar -C "$stage" -cJf "$top/SOURCES/tree.tar.xz" usr
    sed "s/@VERSION@/$ver/" /src/packaging/a22x/modem-userspace/a22x-modem-userspace.spec.in > "$top/SPECS/a22x.spec"
    rpmbuild -bb --define "_topdir $top" "$top/SPECS/a22x.spec"
    pkg=$(ls "$top"/RPMS/aarch64/*.rpm); cp "$pkg" "/out/$target/"
    dnf -y install "$pkg" ;;
pacman)
    useradd -m builder 2>/dev/null || true
    bd=$work/pkg; mkdir -p "$bd"; tar -C "$stage" -cJf "$bd/tree.tar.xz" usr
    sed "s/@VERSION@/$ver/" /src/packaging/a22x/modem-userspace/PKGBUILD.in > "$bd/PKGBUILD"
    chown -R builder "$bd"
    su builder -c "cd '$bd' && makepkg -f --nodeps --noconfirm --skipchecksums"
    pkg=$(ls "$bd"/*.pkg.tar.*); cp "$pkg" "/out/$target/"
    pacman -U --noconfirm "$pkg" ;;
esac

# 3. installed-system checks
root=/usr/lib/a22x
for f in $(find "$root" -name '*.py'); do python3 -m py_compile "$f"; done
python3 -c "import gi; gi.require_version('Gio','2.0'); from gi.repository import Gio, GLib; print('gi ok')"
! ldd "$root/libexec/a22x-hfp/a22x-hfp-bridge" | grep -q 'not found'
getent group a22x-phone || systemd-sysusers a22x-modem.conf
getent group a22x-phone
test -f /usr/share/dbus-1/system.d/a22x-modemd.conf
if command -v xmllint >/dev/null; then xmllint --noout /usr/share/dbus-1/system.d/a22x-modemd.conf; fi
python3 -I -c "import xml.dom.minidom,sys; xml.dom.minidom.parse('/usr/share/dbus-1/system.d/a22x-modemd.conf'); print('policy xml ok')"
test -f /usr/lib/systemd/system/ModemManager.service.d/50-a22x-modemd.conf
for u in a22x-modemd.service a22x-sms-store.service a22x-sim2-kick.service a22x-sim2-kick.timer a22x-ofono.service; do
    test -f "/usr/lib/systemd/system/$u"; done
command -v systemd-analyze >/dev/null && systemd-analyze verify --man=no /usr/lib/systemd/system/a22x-sim2-kick.timer 2>&1 | grep -v -E 'ExecStart|not found|Unit is bound' || true
(cd "/out/$target" && sha256sum * > SHA256SUMS)
echo "OK $target $(ls /out/$target | grep -v SHA256SUMS)"
