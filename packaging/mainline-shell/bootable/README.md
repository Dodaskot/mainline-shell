# Mainline Shell UEFI QA images

Build the Arch desktop and Debian mobile-native packages at the same commit using
their respective packaging directories. Sign both packages with the project key.
Use Arch's official x86_64 cloud image and Debian's official Debian 13
`generic-arm64.qcow2`. Verify and record their published digests before use.

Make a private writable copy of each base with no backing file and resize it to at
least 12 GiB. Build its NoCloud seed with `make-seed.sh ARCH PACKAGE KEYRING SEED`.
Start `boot-vm.sh ARCH DISK RUN_DIRECTORY SEED` online and wait for the guest to
install its package and shut down. The directory must be short enough for QEMU's
Unix socket. This starts no host-facing network services. The appliance has a
locked local `preview` account with graphical console autologin.

Compact the prepared disk with `qemu-img convert -c -O qcow2 BUILT OUTPUT`.
Cold-boot that output with the same `boot-vm.sh` command, omitting the seed. This
uses fresh firmware variables, temporary disk writes, and no network. Use
`VM_DISPLAY=gtk` interactively or `VM_DISPLAY=none` for QMP-driven capture. Set
`OVMF_DIR` or `AAVMF_DIR` when firmware is installed in a different directory.
ARM64 uses QEMU `virt`, not a phone firmware target.

Record `MS7 BOOT PASS`, the installed package and source SHA from the serial
log, and before/after screenshots of a graphical input action. Sign each
verified QCOW2 separately. A VM boot checks the standard package entry point
with software rendering and virtual devices.
