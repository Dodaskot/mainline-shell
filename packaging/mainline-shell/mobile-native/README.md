# Native Mobile package for Debian 13 ARM64

`mainline-shell-mobile-native` installs the Mainline compositor and the **Mainline Shell Mobile** login. It can coexist with the generic `mainline-shell` package. Its only public executable is `mainline-shell-mobile-native`. Select the Mobile entry in a Wayland-capable display manager or start the command as your user from a local TTY. The same command starts a nested session when a parent display is present. For a test with no display hardware, use `mainline-shell-mobile-native --headless-test` with a user-owned `XDG_RUNTIME_DIR`.

## Build on Debian 13 ARM64

Install the following build dependencies from the normal Debian 13 archive.

```sh
sudo apt install build-essential binutils curl hwdata libasound2-dev libatk-bridge2.0-dev \
    libavcodec-dev libavformat-dev libavutil-dev libdisplay-info-dev libegl-dev libffi-dev \
    libgbm-dev libgles-dev libpam0g-dev libpolkit-agent-1-dev libgtk-3-dev libgtk-layer-shell-dev libinput-dev libjson-c-dev \
    libpango1.0-dev libseat-dev libswresample-dev libswscale-dev libudev-dev libwayland-dev \
    libxkbcommon-dev libxml2 libexpat1 meson ninja-build pkg-config python3 wayland-protocols
```

Run from the root of a clean Git checkout or the project source archive. The private library build uses archive files whose hashes are listed in `sources.sha256`. `fetch-sources.sh` can also verify a cache filled from a Debian archive snapshot. The build downloads individual files and extracts the needed backports into a local build directory. APT only uses the usual Trixie sources.

```sh
packaging=packaging/mainline-shell/mobile-native
work=$(mktemp -d)
"$packaging/build-private.sh" "$work/downloads" "$work/deps"
artifacts=$("$packaging/build-shell.sh" "$work/deps/root" "$work/build")
"$packaging/build-deb.sh" "$work/deps/root" "$work/downloads" "$work/out" "$artifacts"
```

The shell build uses a fresh source copy and records its revision and the SHA-256 hashes of the compiled artifacts. The staging step verifies the files against that receipt and installs it alongside the license notices. `build-deb.sh` uses `SOURCE_DATE_EPOCH` or the source revision timestamp and produces identical packages from identical build inputs. The package uses the Debian ARM64 runtime. The Wayland client, Wayland server, xkbcommon, libdrm, Pixman and wlroots copies under the private compositor directory serve the compositor process. The renderer and keyboard resolve Debian's system libraries. The package includes upstream notices, archive input hashes and a manifest of the installed private library hashes. The corresponding Wayland and xkbcommon sources are available in [Debian Sources](https://sources.debian.org/) at versions `1.26.0-1~bpo13+1` and `1.13.1-1~bpo13+1`.
