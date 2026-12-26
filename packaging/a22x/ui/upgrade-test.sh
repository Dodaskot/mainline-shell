#!/bin/sh
# SPDX-License-Identifier: MIT
# CI container only: upgrade-test.sh TARGET plain|full. What a phone goes through: the system's own Phosh is
# there first, then the installer of Mainline Recovery (installer-for-test.sh is a copy of its
# platform/build/a22x-phone-ui.sh) puts the set over it, and takes it back.
#   plain  what recovery installs on Debian, Ubuntu and Fedora    full  as Mobian: all of Phosh, more parts of PipeWire
set -eu
[ "${A22X_BUILD_CONTAINER:-0}" = 1 ] && [ -f /.dockerenv ] && [ "$(id -u)" -eq 0 ] || { echo "CI container only" >&2; exit 2; }
target=${1:?usage: upgrade-test.sh TARGET plain|full} kind=${2:?}
export DEBIAN_FRONTEND=noninteractive
case "$target" in fedora-*) family=dnf ours='[.]a22x[0-9]' ;; *) family=apt ours='+a22x' ;; esac
if [ $family = dnf ]; then
    dnf install -y phosh NetworkManager-wifi mesa-dri-drivers iptables-nft pipewire-utils alsa-utils iproute wireplumber \
        libsamplerate bluez dnsmasq nftables pipewire-pulseaudio mobile-broadband-provider-info NetworkManager-wwan \
        curl tar > /tmp/base.log 2>&1 || { tail -n 30 /tmp/base.log; exit 1; }
    list() { rpm -qa --qf '%{NAME} %{VERSION}-%{RELEASE}\n' | sort; }
    sound() { dnf check > /tmp/check 2>&1 || { cat /tmp/check; return 1; }; }
else
apt-get update -qq
set -- phosh-core network-manager wpasupplicant libgl1-mesa-dri dbus-user-session iptables pipewire-bin alsa-utils \
    iproute2 wireplumber libsamplerate0 bluez dnsmasq-base nftables pipewire-pulse libspa-0.2-bluetooth \
    mobile-broadband-provider-info ca-certificates curl
[ "$kind" != full ] || set -- "$@" phosh-phone gstreamer1.0-pipewire pipewire-libcamera gnome-initial-setup
apt-get install -y -qq --no-install-recommends "$@" > /tmp/base.log 2>&1 || { tail -n 30 /tmp/base.log; exit 1; }
list() { dpkg-query -W -f='${db:Status-Status} ${Package} ${Version}\n' | sed -n 's/^installed //p' | sort; }
sound() { apt-get check -qq && [ -z "$(dpkg --audit)" ]; }
fi
list > /tmp/before

number=$(sed -n 's/^REVISION=//p' /src/packaging/a22x/ui/installer-for-test.sh)
mkdir -p "/srv/dl/phone-ui-$number"
tar -C /artifacts --transform "s#^#a22x-ui-$target/#" -cf "/srv/dl/phone-ui-$number/a22x-ui-$target.tar" install.list repo
cd "/srv/dl/phone-ui-$number"
echo "$target a22x-ui-$target.tar $(sha256sum "a22x-ui-$target.tar" | cut -d' ' -f1)" > phone-ui-packages.txt
sed "s/^INDEX_SHA256=.*/INDEX_SHA256=$(sha256sum phone-ui-packages.txt | cut -d' ' -f1)/" /src/packaging/a22x/ui/installer-for-test.sh > /srv/installer.sh
cd /
A22X_PHONE_UI_DOWNLOADS=file:///srv/dl sh /srv/installer.sh install > /tmp/install.log 2>&1 || { tail -n 60 /tmp/install.log; echo "THE SET WAS REFUSED $target $kind"; exit 1; }
tail -n 1 /tmp/install.log
list > /tmp/with
while read -r pkg _; do
    grep -q "^${pkg%/*} .*\($ours\|~bpo\)" /tmp/with || { echo "not from the set: $(grep "^${pkg%/*} " /tmp/with)"; exit 1; }
done < /artifacts/install.list
gone() { cut -d' ' -f1 "$1" > /tmp/a; cut -d' ' -f1 "$2" > /tmp/b; comm -23 /tmp/a /tmp/b | tr '\n' ' '; }
echo "gone with the set: $(gone /tmp/before /tmp/with)"
sound

sh /srv/installer.sh official > /tmp/back.log 2>&1 || { tail -n 60 /tmp/back.log; echo "NO WAY BACK $target $kind"; exit 1; }
list > /tmp/after
if grep "$ours" /tmp/after; then echo "still there after the way back"; exit 1; fi
for pkg in phosh phosh-core; do
    grep -q "^$pkg " /tmp/before || continue
    [ "$(grep "^$pkg " /tmp/before)" = "$(grep "^$pkg " /tmp/after)" ] || { echo "$pkg is not the system's own again"; exit 1; }
done
echo "gone after the way back: $(gone /tmp/before /tmp/after)"
sound
# What the system had is there again, first of all its keyboard on the screen.
[ -z "$(gone /tmp/before /tmp/after)" ] || exit 1
echo "UI OVER THE SYSTEM'S OWN AND BACK OK $target $kind"
