# Mainline Shell

Mainline Shell is a Wayland shell for Linux phones, tablets and desktops. It runs as a regular user and provides a dedicated Sway session alongside its windowed preview. The shell shares C rendering and interface components with Mainline Recovery. Hardware controls use the services available in the current Linux session.

## Build and start

A C compiler, Make, pkg-config, Wayland client and protocols, xkbcommon, Pango/Cairo, AT-SPI/ATK, GTK 3, zstd, FFmpeg and ALSA are needed to build. The package recipes list exact dependencies for the supported distributions.

    make -j
    ./ui/mainline-shell --wayland --shell-helper "$PWD/shell/desktop.py" --gpu "$PWD/ui/mainline-shell-glass-gpu"

For a system install, prefer a package for your distribution. From source, run sudo make install after the build to install under /usr/local. A package maintainer can stage the same files with make install DESTDIR=/absolute/staging/root PREFIX=/usr. Choose Mainline Shell in your graphical login screen or run mainline-shell-session as a regular user from a local TTY.

[Session, hardware integration and tests](shell/README.md) · [Native packages and signed repositories](packaging/mainline-shell/README.md) · [Source and licenses](docs/mainline-shell-provenance.md)

## Updates

The package remains mainline-shell. Existing installations can continue using the signed Mainline Recovery package repositories and their immutable releases. New updates and package repository links will be published in this project. [Legacy package channel](https://github.com/Dodaskot/mainline-recovery/tree/mainline-shell-packages) · [Releases](https://github.com/Dodaskot/mainline-shell/releases)
