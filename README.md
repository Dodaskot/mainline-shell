# Mainline Shell

Mainline Shell is a Wayland shell for Linux phones, tablets and desktops. It runs as a regular user and provides a dedicated Sway session alongside its windowed preview. The shell shares C rendering and interface components with Mainline Recovery. Hardware controls use the services available in the current Linux session.

The current native desktop and mobile preview is developed on [`desktop-wayland`](https://github.com/Dodaskot/mainline-shell/tree/desktop-wayland). The screenshots and status below describe those builds. This branch carries the earlier shell and its build instructions.

## Screenshots

**Desktop · Daylight**

<img src="docs/screenshots/desktop-daylight.png" alt="Mainline Shell desktop with Files, Settings, Terminal, a top panel and a dock" width="1000">

Native Arch Wayland session started through SDDM in a QHD KVM guest, with live Files, Settings and VTE Terminal windows. [View the same desktop in Graphite](docs/screenshots/desktop-graphite.png).

**Mobile · Daylight**

<img src="docs/screenshots/mobile-daylight.png" alt="Mainline Shell mobile Home with the clock, favorites, app search and bottom navigation" width="360">

Isolated native mobile Wayland session at 360 × 640 logical pixels and 2× output scale.

## Current status

| Area | Working in the preview | Still being verified or developed |
| --- | --- | --- |
| Desktop session | Direct Wayland login, top panel and dock, launcher, window overview, display profiles, scale and rotation, maximize, snap, fullscreen and restore. | Mixed-scale and hotplug tests use isolated sessions. A full qualification on a physical three-monitor setup remains open. |
| Mobile session | Home, Apps, Windows, Panel, touch and keyboard input, rotation, system keyboard for external apps, and power-button locking on a native login. A22x checks cover Files, display mode reporting, rotation and the Wi‑Fi and Bluetooth pages. | Hardware Wi‑Fi association, Bluetooth pairing, and frame pacing are still being verified. The current OnePlus 15 Termux preview is unverified. |
| Built-in apps | Files with desktop and mobile layouts, a VTE terminal with a PTY, Browser navigation and downloads, local media playback, and theme settings. | Decoded video inside the built-in Browser, direct video-element fullscreen, and complete visual coverage of the desktop and mobile designs are in progress. |
| System integration | Wi‑Fi credentials and Bluetooth pairing dialogs tested with private services, PipeWire sound routing, notifications, and an i3/Sway shortcut importer with conflict diagnostics. | Radio and sound controls depend on the installed services and devices. The shortcut importer supports a subset of i3/Sway commands. |

Daylight, Aurora, Graphite and AMOLED are built in. Aero is an external theme import. The screenshots are runtime captures from the Arch 0.1.8-60 preview.

## Build and start

A C compiler, Make, pkg-config, Wayland client and protocols, xkbcommon, Pango/Cairo, AT-SPI/ATK, GTK 3, zstd, FFmpeg and ALSA are needed to build. The package recipes list exact dependencies for the supported distributions.

    make -j
    ./ui/mainline-shell --wayland --shell-helper "$PWD/shell/desktop.py" --gpu "$PWD/ui/mainline-shell-glass-gpu"

For a system install, prefer a package for your distribution. From source, run sudo make install after the build to install under /usr/local. A package maintainer can stage the same files with make install DESTDIR=/absolute/staging/root PREFIX=/usr. Choose Mainline Shell in your graphical login screen or run mainline-shell-session as a regular user from a local TTY.

[Session, hardware integration and tests](shell/README.md) · [Native packages and signed repositories](packaging/mainline-shell/README.md) · [Source and licenses](docs/mainline-shell-provenance.md)

## Use the shell

Home, Apps, Windows and Panel are available from the bottom navigation. Home opens pinned tools and resumes recent tasks. In Files, use a row menu or long press to select items, then use Copy or Move and paste into the destination folder. Move uses an atomic rename within a filesystem. The Files menu also opens the available volumes.

Settings groups the controls by task. In Appearance, choose a theme from the previews and use Undo to return to the previous theme. The SDDM sign-in theme can be selected on systems that run SDDM with a Qt 6 Wayland greeter. [Session and sign-in setup](shell/README.md)

## Updates

The package name is mainline-shell. Follow the signed channel instructions for your distribution and architecture. Existing Mainline Recovery releases and channels remain available. [Mainline Shell package channel](https://github.com/Dodaskot/mainline-shell/tree/mainline-shell-packages) · [Legacy package channel](https://github.com/Dodaskot/mainline-recovery/tree/mainline-shell-packages) · [Releases](https://github.com/Dodaskot/mainline-shell/releases)
