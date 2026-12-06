# Mainline Shell — Wayland development preview

Mainline Shell reuses the C renderer, visual components, themes, glass shaders,
file browser/editor and PTY model from Mainline Recovery. It is a new user
session target in the same source tree. The recovery image remains a separate
build target.

The migration register covers 101 screens. It identifies 13 reusable pages,
28 pages that need desktop adapters and 60 maintenance screens. Each entry
tracks the available desktop evidence. [Component register](../docs/mainline-shell-components.json)

## Desktop features in the working tree

- A real `xdg-shell` client for testing inside an existing Wayland desktop and a
  `wlr-layer-shell` desktop surface for the separate session.
- Frame callbacks, three released-before-reuse SHM buffers, configure/resize,
  pointer, touch, wheel, xkbcommon keyboard layout/compose/repeat and clean exit.
- The existing renderer and public Graphite, Daylight, Aurora and AMOLED themes.
  The existing surfaceless EGL/GLES helper runs without recovery DRM or module
  setup. The renderer composites directly from the GPU helper buffer into a released Wayland SHM buffer, with a CPU fallback.
- Glass lighting follows continuous tilt when the Linux IIO accelerometer permits
  direct reads. On drivers that return `EBUSY` while a service owns the hardware
  buffer, the configured light direction stays anchored to the panel and follows
  Wayland output rotations and reflections. Elevation stays at its configured
  value. Continuous tilt resumes when the next raw or processed read succeeds.
  SensorProxy 3.7 supplies named orientations for auto-rotation and exposes no
  continuous gravity vector. [SensorProxy 3.7 D-Bus interface](https://gitlab.freedesktop.org/hadess/iio-sensor-proxy/-/blob/3.7/src/net.hadess.SensorProxy.xml)
- A searchable, paginated XDG application launcher using GIO. Desktop `Exec=` is not parsed
  as shell code by this project.
- Real external-window listing, activation and closing on compositors that
  implement `wlr-foreign-toplevel-management`, with stable window IDs.
- XDG user preferences, a separate user runtime, and no root requirement.
- The existing file browser, text editor, search/sort controls and basic file
  operations backed by Home, the system tree (read-only), and mounted user
  media. Volume/entry identities and stale text checks remain explicit.
- In the embedded browser, Alt+Left and Alt+Right follow the current tab’s
  history. Ctrl+R or F5 reloads the page. Ctrl+T opens a tab ready for an
  address, and Ctrl+W closes the current tab.
- The Browser runs Chromium as Mainline Recovery does (`web_launch.py`,
  `web_session.py`, `ui/web_compositor.c`): Chromium draws into a private
  off-screen Wayland display at the shell's own density, and the shell copies
  each page frame 1:1, video and its fullscreen included.
- The existing terminal UI and supervisor, now with `--mode desktop`: current
  user shell, private IPC, bounded output ring, PTY resize and descendant
  cleanup, without a recovery storage lease.
- The shared photo viewer decodes files from the selected directory, supports
  zoom and rotation and saves an image as wallpaper. The theme editor and
  importer use the current user's XDG configuration. The shared Player
  opens local media through FFmpeg and the shade controls MPRIS players.
- Quick Settings reads NetworkManager, BlueZ, UPower and WirePlumber state and
  sends supported control changes to the corresponding service. The file
  browser uses UDisks2 for removable volumes.
- Session locking through gtklock or swaylock with compositor enforcement and PAM.
- An isolated Sway session entry and native package recipes for DEB, RPM and
  pacman. Installation adds a selectable session; it does not change the
  existing login choice.

The dedicated session provides a system keyboard through Squeekboard, wvkbd or the bundled Wayland virtual-keyboard client.
The shared editor exchanges UTF-8 through the Wayland clipboard. Existing internal
recent-page cards and external toplevel windows are different data sources.

## Native packages

Preview 0.1.6 ships through signed APT, DNF and pacman channels. All eleven targets installed 0.1.5 by name, upgraded to 0.1.6, verified dependencies, the executable and Wayland session entry, and removed the package. The release includes 21 files with verified SHA-256 digests. Both x86_64 and ARM64 passed the Sway session tests. [Release](https://github.com/Dodaskot/mainline-recovery/releases/tag/shell-v0.1.6-preview-e455329c) · [Installation](https://github.com/Dodaskot/mainline-recovery/tree/mainline-shell-packages) · [Upgrade CI](https://github.com/Dodaskot/mainline-recovery/actions/runs/46896342466)

In isolated Arch x86_64, `yay -Bi .` built and installed `mainline-shell-git 0.1.6.r24.ge455329cada0` using the release's `PKGBUILD`, `.SRCINFO` and public GitHub source. Pacman checked all 82 installed files. The AUR lookup returned zero matches. Installation by name with `yay -S mainline-shell-git` awaits AUR publication. [Recipe and kit generation](../packaging/mainline-shell/README.md)

## Build and run

See [package documentation](../packaging/mainline-shell/README.md) for native
build dependencies, package names, session controls and release provenance.

```fish
make -C ui wayland
set -lx MAINLINE_SHELL_LIBDIR "$PWD/shell"
set -lx MAINLINE_SHELL_HELPER "$PWD/shell/desktop.py"
set -lx MAINLINE_SHELL_PLAYER "$PWD/ui/mainline-shell-player"
./ui/mainline-shell --wayland --terminal-helper "$PWD/terminal.py" --gpu "$PWD/ui/mainline-shell-glass-gpu"
```

Run from an existing **unprivileged Wayland session**. Do not pass `--device`,
`--fixture-root`, `--allow-power-actions` or framebuffer/evdev paths to the
shell. These are recovery controls and are rejected by the desktop target.
The root build target compiles the dedicated Wayland client and its session helpers.

After installing a matching native package, `mainline-shell` opens the windowed
preview. Select **Mainline Shell Mobile** at login for the direct compositor
session. The **Mainline Shell (Sway test session)** entry runs the Sway profile.
On a wide display Home uses two columns and the launcher shows four entries
per row. Settings, Files and the window overview also use two columns when space permits. On narrow displays they retain their portrait layouts.

Build the Wayland client and compositor, then stage the direct mobile profile
with `sh packaging/mainline-shell/stage-mobile.sh STAGING_ROOT PREFIX`.
The native mobile launcher holds logind's `handle-power-key` inhibitor for
the login. A short power-button release requests the session locker. A nested
preview keeps its own Wayland and D-Bus sockets.

On a system with a graphical login, choose your Linux account and desktop session at sign-in. **Settings → Power → Switch user** locks the current session and opens the greeter on supported seats, keeping applications running. [Login and touch keyboard setup](../docs/mainline-shell-login.uk.md)

## Desktop integration and hardware qualification

Native Desktop starts a separate Wayland runtime and D-Bus session at login.
FileChooser and its permissions belong to that login. Portal grants expire
at logout. Audio continues to use the user's PipeWire session. ScreenCast
is unavailable in the direct desktop profile.

Native Desktop supplies a themed titlebar to Wayland applications that request
server-side decoration through `xdg-decoration`. The app's content and any
client-side decoration remain under the client's control. The titlebar has
minimize, maximize/restore and close controls. Drag it to move the window, or
drag its top edge or corners to resize it. Maximized windows fit between the
reserved panels, while fullscreen windows use the complete output.

Open the Windows overview with **Super+Tab** and move between controls with
**Tab** or **Shift+Tab**. Press **Enter** or **Space** to focus, minimize, maximize,
restore, or close the named window. Screen readers can find and activate the
same controls in the native overview through AT-SPI.

The direct desktop compositor fades new and restored windows. Minimizing or
closing a window can fade a short snapshot while input and focus move
immediately. A compositor close request reaches the app immediately, and the
fade starts when the app actually unmaps. The same transition runs when a
Wayland or Xwayland app closes on its own. Fullscreen windows and unsupported
snapshots settle immediately.
Choose **Animations → Off** or set **Motion duration** to zero for all outputs
to disable these transitions.

The dedicated session owns notifications and DND, an on-screen keyboard,
desktop portals and a compositor session lock. Auto-rotation uses SensorProxy
and output management for a single active internal panel. Enable it from Settings. Panel
power-off, disabling rotation or ending the session releases the sensor.
The user-session adapters query the Linux services and display available
capabilities for the current hardware. On minimal installations, install
UPower for battery status, iio-sensor-proxy for rotation and the BlueZ service
for Bluetooth.

In Settings → Glass, **Light follows the phone** uses the display accelerometer to
move the reflection with the device. The native Linux session reads IIO axes
without changing the kernel buffer or its owner. On Sway, covering the whole
shell, locking it or powering the display off suspends sampling. A stationary
surface can check its visibility without uploading an image. With the GPU
enabled, a change in lighting reuses the already uploaded scene.

On an Ubuntu 24.04 KVM seat, a locally built 0.1.2 DEB drove Restart and Power off through the shell's confirmation dialogs. QEMU recorded a guest reset, a return to greetd with a new boot ID and a guest shutdown. A separate Bluetooth test on the 0.1.1 package with the corrected workers used BlueZ and two virtual HCI controllers for discovery, numeric pairing, reconnection, a 28-byte encrypted GATT read and bond removal.

On a physical Arch x86_64 PC, a window in the existing Sway session ran the executable extracted from the signed 0.1.5 pacman package. The Radeon RX 5600 XT rendered Home. The captured window was 1004×1750, and an independent AT-SPI client read the Ukrainian labels for Home and Applications.

On a Samsung Galaxy A22 5G (SM-A226B), the graphical Recovery installed Debian 13 ARM64 and the signed 0.1.5 package on internal eMMC. The phone booted kernel `7.2.0-a22x+ #166`. After installing Debian's `layer-shell-qt` plugin, SDDM authenticated a regular user and started Mainline Shell on seat0. Panfrost rendered Home on Mali-G57 at 1080×2408. A synthetic swipe through the Himax input device opened Applications, and the back gesture returned Home. [Samsung installer fix](https://github.com/Dodaskot/mainline-recovery/commit/4e3d9626e53c67b9c65fcf10b4d0698bdad8aa0c)

APT later upgraded the same phone to signed 0.1.6 by name. The running renderer and the installed gtklock 4 module matched the release's ARM64 package. With the installed module, the on-screen keyboard authenticated through PAM and returned to the existing session. The Recovery installer profile can provision compatible gtklock and the optional Bluetooth, battery and rotation providers. [Recovery provisioning source](https://github.com/Dodaskot/mainline-recovery/commit/e19fd5b9ea8532c76b08f279a1c9d784ea6737d9)

On a physical OnePlus 15, signed APT upgraded the rootless Debian ARM64 preview from 0.1.4-1 to 0.1.5-1. The running executable matched the release package. The outer Termux:X11 window showed Home at 1272×2772 using the native Android EGL helper and Adreno 840. With the gravity helper running from the Termux filesystem, Sway reported 555 presented frames driven by the physical sensor. The renderer reused the scene for 526 lighting-only updates. An earlier 0.1.4 test exercised Files and Quick Settings with a synthetic pointer in Sway. [Qualification matrix](../docs/mainline-shell-readiness.uk.md)

The compositor supplies frame feedback through the presentation-time protocol.
The renderer samples its strided GPU buffer directly into released Wayland
SHM buffers. The readiness report distinguishes measured user-session behavior,
native package tests and physical phone qualification. [Results and remaining hardware checks](../docs/mainline-shell-readiness.uk.md)

## Evidence and retained functionality

- [Full recovery UI audit](../docs/mainline-shell-ui-audit.uk.md)
- [Machine-readable screen register](../docs/mainline-shell-components.json)
- [Service tests](tests/test_services.py)
- [Package recipes and CI](../packaging/mainline-shell/README.md)

Code presence, host tests, compositor smoke tests and device qualification are
reported separately. A successful package build does not qualify every feature
on that distribution or on the phone.


## Test on an Android phone

Install Termux and the Termux:X11 Android app. In Termux, run the following
from a checkout of this branch. Setup creates the separate Debian 13 arm64
environment `mainline-shell-trixie` and installs the signed package by name.
Setup installs the companion Termux:X11 CLI. From the source checkout, Termux Clang builds the native EGL helper and probes the Android gravity sensor. The **Light follows the phone** setting requires the preview process to receive samples from that helper. On the OnePlus 15, the helper ran from the Termux filesystem through a link in Debian. To update the helper on an existing installation, run setup from the updated source checkout and restart the preview.

```sh
sh shell/preview/termux.sh setup
sh shell/preview/termux.sh start
```

Open Termux:X11 to use the session. To end it from a second Termux tab, run
`sh shell/preview/termux.sh stop`. The preview uses Android's screen lock.
It reads Android's time zone when the session starts.
With a direct mobile build staged inside the Debian guest, run
`sh shell/preview/termux.sh start-direct /absolute/guest/prefix` from Termux.
Run `sh shell/preview/termux.sh stop-direct` to end that session. The direct
profile starts on the same Weston and Termux:X11 display bridge and uses
the Android time zone, native EGL helper and gravity sensor when available.

On the OnePlus 15, Settings rendered at 1272×2772 in the outer X11 window
after the Android activity supplied its portrait dimensions. The phone runs
the Linux programs locally in PRoot. Android provides the display and owns
the hardware. [Termux:X11 installation](https://github.com/termux/termux-x11#setup-instructions)

## Desktop widgets and shortcuts

Open **Home** from the dock for the clock and app shortcuts. It opens on the
display where you invoked it. The dock uses icons for app controls and keeps
the label on the search field.

Right-click an app in the launcher or the dock and choose **Add to desktop**.
Right-click the wallpaper and choose **Add widget** to place a clock, volume or
Wi-Fi tile. Right-click a desktop tile to move or remove it. Select **Move**,
then click its destination. Positions are saved per display.

Custom widgets can provide text without running a plug-in inside the shell.
Create `~/.config/mainline-shell/desktop-widgets.json` or use the corresponding
`XDG_CONFIG_HOME` directory. Put each widget in an object keyed by a stable
identifier. After saving the file, select the widget from **Add widget**.
An external program can atomically replace the file to update the value while
the session is running. The shell supplies the tile, glass and typography.

```json
{
  "backup": {
    "title": "Backup",
    "value": "Complete",
    "detail": "Local drive"
  }
}
```

## Desktop keyboard shortcuts

Open **Configure panel → Keyboard shortcuts** in the Mainline desktop session.
Import preview reads the selected i3 and Sway configurations and shows the
supported entries in an editable profile. Diagnostics identify the source
line and the definition that wins a duplicate. Apply validates and saves the
profile in the Mainline configuration directory. The compositor uses the
saved profile on subsequent desktop logins.

The native profile supports XKB keycodes and keysyms, explicit layout groups,
first-layout physical symbols with `--to-code`, keyboard device selectors,
press/release and repeat control, shortcut inhibitors, and named modes.
Escape returns to the default mode when the current mode has no Escape binding.
Actions include focus and moving windows, display selection, relative pixel
resize, fullscreen, close, and Mainline panel shortcuts such as `mainline dock`.
An `exec` action takes an argument list. A shell expression can be placed in
one quoted argument to an explicitly named shell. The command starts on
activation of the applied shortcut.
For imported i3 and Sway bindings, a whole quoted `exec` command is parsed
into its arguments. The importer also translates `&&` chains of literal
commands, preserving the rule that the next command runs only if the previous
one succeeds. Other shell syntax in an imported command appears in the
diagnostics.

Each desktop display has its own workspaces numbered 1–10. Select one from
its top panel or with Super plus the number, and use Super+Shift plus the
number to move the focused window on that display. The 0 key selects workspace
10. The overview includes a workspace menu for each window. Imported `workspace number N` and
`move container to workspace number N` actions use the same policy. If the
number has a label suffix, Mainline uses its numeric identity.
Workspace placement is session-local. A window moved to another display goes
to that display's active workspace.

Tiling, named or relative workspace selectors, window criteria, and bindings
with `--locked` appear in the import diagnostics. Configuration autostart and
dynamic include expressions are skipped. The direct Wayland compositor owns
shortcut dispatch for this session.

## Mainline sign-in screen

On a narrow portrait output, the Mainline greeter opens on a Recovery-style
clock. Swipe up or tap the action to reveal the sign-in form. The desktop
profile opens the form directly. Both profiles offer the touch keyboard with
two alphabetic layouts and symbols. SDDM supplies the user and session lists,
handles PAM and starts the chosen session. You can also enter a user name.

The status row displays connected Wi-Fi from NetworkManager, Bluetooth from
BlueZ and the battery from UPower when those providers report them. The theme
reads the system bus before sign-in.

The native packages install the theme at `/usr/share/sddm/themes/mainline-shell`.
Use SDDM 0.21 built with Qt 6 and the Qt Quick Controls module. On a
Wayland SDDM installation, select the theme in an SDDM configuration drop-in:

    [General]
    InputMethod=
    [Theme]
    Current=mainline-shell

The empty input method lets the theme present its own touch keyboard. The theme
selects the mobile profile automatically on portrait outputs narrower than 600
logical pixels. For a phone that boots in landscape, set `Profile=mobile` under
`[General]` in the theme's `theme.conf.user`. Set `Profile=desktop` to open the form
directly on a narrow desktop output. The display manager and its compositor
handle power-button events before sign-in.

To preview the source theme from an existing Wayland session, run
`sddm-greeter-qt6 --test-mode --theme "$PWD/shell/greeter"`. The packaged theme
also includes the status plug-in.
[SDDM theme interface](https://github.com/sddm/sddm/wiki/Theming)
