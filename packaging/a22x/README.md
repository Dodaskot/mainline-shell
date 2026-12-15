# A22x (SM-A226B) packages

Native packages for every Linux system in the Mainline Recovery catalogue (Debian 13, Mobian 13, Ubuntu 24.04 and
26.04, Fedora 45, Arch Linux ARM, Manjaro ARM), built and install-tested in each target's own arm64 container by
`.github/workflows/a22x-packages.yml`.

| Package | Contents |
|---|---|
| `a22x-modem-userspace` | ModemManager-compatible dual-SIM service (`Modem/0` = SIM1, `Modem/1` = SIM2, each with Voice/Messaging/USSD), automatic SIM2 start, data-SIM selection for NetworkManager/GNOME Settings, Bluetooth HFP over BTCVSD (compiled per distro), SMS storage, oFono adapter. API: `usr/share/doc/a22x-modem-userspace/API.uk.md`. |

Device-local data (kernel modules and parameters, Bluetooth address, SIM identifiers, stock modem captures) is never
part of these packages; the kernel modem kit comes with the A22x BOOT image.

Planned: Phosh, GNOME Calls, Chatty and GNOME Settings with the dual-SIM patches, rebased on the newest upstream
release for every target and rebuilt automatically when a target distribution ships a newer version.
