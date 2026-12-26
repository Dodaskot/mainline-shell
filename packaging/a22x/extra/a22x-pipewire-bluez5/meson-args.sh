#!/bin/sh
# meson-args.sh meson_options.txt: every feature off except those of the bluez5 plugin
on=' spa-plugins audioconvert bluez5 dbus support libusb bluez5-backend-hsp-native bluez5-backend-hfp-native bluez5-backend-native-mm bluez5-backend-ofono bluez5-backend-hsphfpd bluez5-codec-lc3 '
awk '/^option\(/ { split($0, p, "\047"); name = p[2] } /type *: *\047feature\047/ { print name }' "$1" |
while read -r name; do
  case $on in *" $name "*) echo "-D$name=enabled" ;; *) echo "-D$name=disabled" ;; esac
done
echo -Dsession-managers=[]
