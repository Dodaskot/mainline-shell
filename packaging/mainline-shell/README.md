# Mainline Shell 0.1 — development preview

Mainline Shell adapts the Mainline Recovery renderer, themes, glass effects
and application interfaces for a normal user Wayland session. The direct
desktop and mobile sessions run the Mainline compositor on wlroots. The
signed preview packages use the Sway session described below.

The dedicated session uses a compositor session locker and PAM. The readiness
matrix records which workflows have run in a virtual machine or on hardware.

## Start

`mainline-shell` opens a window in an existing Wayland desktop.
The **Mainline Shell (Development)** entry in your login screen starts the
separate session. Installing the package adds that entry; it does not select
it, change automatic login, or replace your current desktop.

The built-in browser is the system's Chromium, run as in Mainline Recovery: an
off-screen compositor (`mainline-web-compositor`) hands its pages to the shell,
drawn at the output's own pixels. Chromium's sandbox stays on, and on the PC its
site isolation too. If the system denies the sandbox (no user namespaces and no
setuid `chrome-sandbox`), **Open in system browser** sends the current address or
search to your default HTTP or HTTPS handler. You can also choose it from the
browser menu. The profile is private to you in `~/.local/share/mainline-shell/browser`.
The Downloads page saves attachments to your XDG Downloads folder and can reveal a completed file in Files.

External applications open on the Apps workspace. Tap the bottom handle to go Home. Swipe up from the lower edge to open the application launcher, including above fullscreen applications. Swipe right on
the handle to show the system keyboard for the focused app, and swipe left
to hide it. **Super+K** toggles the keyboard. The session supports Squeekboard, wvkbd and a bundled virtual keyboard with English and Ukrainian layouts. Squeekboard also follows the
user’s GNOME screen keyboard and input source preferences. On a
touchpad, swipe up with three fingers for the launcher or sideways to switch
applications. **Super+H** goes Home, **Super+A** shows the workspace of running applications, **Super+Tab** and
**Super+Shift+Tab** cycle applications, and **Super+F** toggles fullscreen.
**Super+L** locks the session. The mobile and compatibility profiles can use
`swayidle` for a five-minute idle lock. The direct desktop starts its own sleep
guard. Settings offers Suspend when logind permits it and the session's guard
holds a delay inhibitor. The guard waits for the PAM locker to acquire the
Wayland session lock before releasing the inhibitor.

Settings → Power offers logout on the dedicated compositor and queries logind for restart and power-off on an active local seat. System information shows the current Linux system and links to the Files volume list.

The brightness slider uses logind for a kernel backlight. For an external
DDC/CI monitor in Sway it can use the optional ddcutil-service 1.0.14 or
later on the session bus. The label shows the monitor model. The shell
matches the focused output by EDID and rechecks the target when the slider
is released.

## Package formats and installation

The [direct Arch desktop recipe](desktop/PKGBUILD.in) builds
`mainline-shell-desktop` with its own SDDM entry. From a Git checkout, run
`sh packaging/mainline-shell/desktop/build-arch.sh /absolute/build/directory`
as an ordinary Arch user. For the direct mobile source stage, run
`make install-mobile DESTDIR=/absolute/staging/directory PREFIX=/usr` on a
system with the compositor build dependencies.

A matching, built package can be installed with:

```sh
sudo apt install ./mainline-shell_VERSION_ARCH.deb
sudo pacman -U ./mainline-shell-VERSION-ARCH.pkg.tar.zst
sudo dnf install ./mainline-shell-VERSION.ARCH.rpm
```

These show the native package-manager syntax. Use the actual file name of a
release asset for your distribution and architecture. A file built on
Arch is not a Debian or Fedora binary merely because it was rewrapped.

For installation by package name, configure the signed repository for the
exact target distribution and architecture. The package channel lists the signing
fingerprint, repository URLs and consumer configuration. [Standalone package channel](https://github.com/Dodaskot/mainline-shell/tree/mainline-shell-packages) · [Legacy package channel](https://github.com/Dodaskot/mainline-recovery/tree/mainline-shell-packages)

The AUR recipe for `mainline-shell-git` is in `aur/`. After publishing a
source update, run `python3 packaging/mainline-shell/aur-kit.py PUBLIC_COMMIT OUTPUT_DIRECTORY`
as an unprivileged Arch user. The generator verifies the public branch tip,
runs the recipe’s VCS version function, and regenerates `.SRCINFO` with
`makepkg`. The output contains both AUR submission files. AUR publication
and installation by name through `yay` have their own verification step.

## Build and stage

The native build links Wayland, xkbcommon, DRM, Pango/Cairo, ATK Bridge,
GTK 3, gtk-layer-shell, FFmpeg and ALSA. It also needs a C compiler, Make,
pkg-config, wayland-protocols and Python 3. Use the complete package list for
your target and its native packaging tools.

- Debian, Ubuntu and Mobian declare the package names in [debian/control](debian/control).
- Fedora declares the required pkg-config interfaces in [mainline-shell.spec](mainline-shell.spec).
- Arch and Manjaro list the runtime and build dependencies in [PKGBUILD.in](PKGBUILD.in).

```sh
make -C ui wayland
sh packaging/mainline-shell/stage.sh "$PWD/out/stage"
python3 packaging/mainline-shell/source-archive.py "$PWD/out"
sh packaging/mainline-shell/build-package.sh "$PWD/out"
```

The staging command requires an explicit staging root and never installs into
the running host. The last command builds the native package for the current
distribution. It does not install build dependencies or the resulting package.
Build ARM64 packages in an ARM64 target distribution. CI builds each target
against its own libraries.

Binary packages contain only the desktop helpers, renderer, GPU helper,
session files and notices. No firmware, recovery image, partition writer or
recovery root service is installed. The GPU helper uses the target
distribution's EGL/GLES/Mesa libraries. Application discovery and launch use
GIO through the distribution's Python GObject package (python3-gi on Debian
families, python3-gobject on Fedora, python-gobject on Arch).

## Distribution scope

The recovery catalogue contains Debian 13, Ubuntu 24.04 and 26.04, Fedora 45,
Arch Linux ARM, Manjaro ARM Minimal/Phosh/Plasma, and Mobian 13 Phosh/Plasma.
The defined native package targets are:

| Target | Build userspace | Architectures |
| --- | --- | --- |
| Debian 13 | Debian trixie | amd64, arm64 |
| Mobian 13 | Debian trixie base | arm64 |
| Ubuntu 24.04 | Ubuntu 24.04 | amd64, arm64 |
| Ubuntu 26.04 | Ubuntu 26.04 | arm64 |
| Fedora 45 | Fedora 45 | amd64, arm64 |
| Arch Linux | Arch rolling | amd64 |
| Arch Linux ARM | Arch Linux ARM aarch64 | arm64 |
| Manjaro ARM | Manjaro ARM aarch64 | arm64 |

Release assets become available only after successful native package builds,
container installation checks and the separate regression gate. The Mobian
label uses Debian 13's userspace; it does not certify Mobian hardware, modem
or session integration. Catalogue availability and successful package builds
are separate from testing the shell on the actual device.

The README also records a prior imported postmarketOS image. It is not a
catalogue entry; generic Alpine/OpenRC or APK packaging is not implemented
by this preview. Existing zypper mappings for recovery provisioning likewise
do not establish an openSUSE qualification for Mainline Shell.

## Package repositories and updates

The native build produces a per-target `packages.json` with package sizes and
SHA-256 hashes. Build one repository snapshot per target using the full
fingerprint of your OpenPGP signing key and a new output directory.

```sh
python3 packaging/mainline-shell/repository.py /path/to/target/packages.json /path/to/new/repository "$SIGNING_FINGERPRINT"
```

For `mainline-shell-desktop` on Arch x86_64 or `mainline-shell-mobile-native`
on Debian 13 ARM64, pass the tested archive and its recorded SHA-256 directly.
The generator checks the archive's package name, version and architecture,
then writes the signed repository and a `packages.json` receipt.

```sh
python3 packaging/mainline-shell/repository.py "$PACKAGE" "$NEW_REPOSITORY" "$SIGNING_FINGERPRINT" \
  --package-sha256 "$TESTED_PACKAGE_SHA256"
```

The direct Arch repository uses `[mainline-shell-desktop]` in `pacman.conf`
with `SigLevel = Required DatabaseRequired`. Its database aliases are regular
files for static HTTP hosting. Publish the direct Debian snapshot under its
own URL and reference the archive key through APT `Signed-By`. The Debian
package can be installed alongside the generic `mainline-shell` package. The
Arch desktop package conflicts with the generic package because both install
files into the same session directory.

The native Arch x86_64 dock checks the `archlinux-desktop-amd64` directory on
the project's `mainline-shell-packages` branch. It ships the channel's public
key, fingerprint `AF8FA89C6EF24A2CC551E6BEB527FBF797719246`. To advance the
preview, publish the tested package and its signed repository snapshot together
in that directory, using a higher Arch package version.

Dock updates install in `~/.local/share/mainline-shell-installs/`. The direct
login launcher follows the `current` link once per login. Existing processes
retain their original version. Removing this link between sessions restores
the system-installed version. Administrators can still update the system
package through pacman.

The dock's **Updates** panel also shows how many operating-system packages
are pending. Arch and Manjaro use pacman, Debian and Ubuntu use APT, and
Fedora-family systems use DNF. Other distributions can use PackageKit when
`pkcon` and the PackageKitGlib introspection package are available. With
`pacman-contrib`, Arch counts packages from fresh repository metadata in a
private database. Arch without `checkupdates` and APT count from cached lists.
The **Update system** action starts the distribution's full package upgrade in
an interactive Mainline Terminal. It leaves authentication and package review
to the system's administrator tool and package manager.

For private testing, set `source` to an absolute repository directory or an
HTTPS repository URL and `keyring` to the absolute path of its trusted binary
OpenPGP public keyring in `$XDG_CONFIG_HOME/mainline-shell/desktop-update.json`
(`~/.config` by default).

The generator verifies the original package hashes. For APT it produces a
flat repository with Packages, Packages.gz, Release, Release.gpg and InRelease.
For DNF it signs the RPMs and repomd.xml. For pacman it creates signed
packages and a signed mainline-shell database. Publish all files together,
preserving the pacman database aliases. Distribute the signing fingerprint
through an independently trusted channel.

CI uses a temporary key per build to install `mainline-shell` by name from the
signed repository inside the target container. It loads the binary, checks the
installed desktop session entry and navigation libraries, removes the package,
and records the result in `repository-test.json`. The regression job exercises
the user PTY, staged files, desktop controls and headless Sway session.

Every release contains the scoped source archive, native packages,
`packages.json` and SHA256SUMS. The collector checks the complete target
matrix, file digests and the contents of every target's source archive against
the source commit. A `shell-v*` tag, explicit manual dispatch, initial branch
publication, or commit containing `[shell-release]` requests a prerelease after
the required checks pass.

To stage the public consumer workflow on a package-channel checkout, run
`sh packaging/mainline-shell/channel/stage.sh /path/to/channel-checkout`.
Each target installs by name over anonymous HTTPS and validates the package.
On a version change the previous release installs from its immutable channel
commit, then upgrades through the current public repository.
