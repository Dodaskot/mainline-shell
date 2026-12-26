# GNOME phone package checks

The Debian 13 and Ubuntu 26.04 recipes build and install into **two different
disposable arm64 containers**. A successful build alone does not publish an
artifact. The second container checks the package set, architecture, expected
version suffix, dependency consistency, ELF linkage and GLib schemas. No host
installation, UI session, modem or phone is used. Debian package compatibility
does not by itself qualify an installed Mobian system.

## Inputs and reproduction

1. Run `python3 -B packaging/a22x/ui/test_backport.py -v` without privileges.
2. Use the UI job in `.github/workflows/a22x-packages.yml` for the two container
   steps. The scripts reject host execution. A fresh cache builds the entire
   chain. Only outputs whose files match a completed cache manifest for the
   current dependency prefix go into the local APT repository.
3. Review the release in `chains/` before changing a version. Verify the SHA-256
   of its `.dsc` against the appropriate Debian or Ubuntu source index and check
   the source inputs and patch order. The builder checks that pin and every
   listed source size and SHA-256 before extraction. Increment the package
   revision for changes to a shipped build. These checks do not pin every
   container layer or distribution update, or establish bit-for-bit identity.

## Fedora 45 and Arch Linux ARM

The independent `ui-native` matrix builds local RPM and pacman packages
on arm64. Run `python3 -B packaging/a22x/ui/rpm-pacman/test_native_ui.py -v`
for the offline recipe checks. The job starts the builder and the installation
test in separate disposable containers. It publishes only after comparing the
installed packages to the built files and checking ELF dependencies, the MM
plugin, D-Bus service files, desktop entries, Phosh portal configuration and
both line preference schemas.

| Package | Fedora 45 source | Arch recipe |
| --- | --- | --- |
| Calls | 51.1-1.fc45 | 51.1-2 |
| Chatty | 0.8.9-14.fc45 | 0.8.9-10 |
| Phosh | 0.59.0, with the recipe of 0.57.0-1.fc45 | 0.59.0-1 |
| phoc | 0.59.0, with the recipe of 0.57.0-2.fc45 | the package of Arch Linux ARM |
| GNOME Settings | 51.2.1-2.fc45 | 51.2.1-1 |

* `rpm-pacman/sources.json` pins the inputs. Fedora requires both the
  source RPM digest and the Fedora 45 signing key fingerprint. Apply UI
  patches after the native prep section, including the distribution's
  Chatty worker shutdown fix. Skip only the four overlapping test hunks.
  The Fedora Calls package keeps its MM plugin and the distributor's choice
  to exclude the oFono plugin. This job tests package composition. An
  independent oFono client must verify the separate API.
* Arch recipes use fixed release archives with vendored subprojects, pinned
  packaging files and SHA-256 checks for each local source. Preserve Arch's
  build functions, tests and split packages. Resolve the virtual keyboard
  and QR library dependencies to stevia and qrcodegen-cmake. Generate
  `en_US.UTF-8` from glibc's locale sources inside the disposable Arch build
  container. Chatty's message-row test requests this locale in gtk_test_init.
  Run all Phosh tests sequentially on one automatically selected Xvfb
  display. Keep that display open between GTK clients with `-noreset`.
* Start both Arch UI containers with Docker's
  [no-new-privileges](https://docs.docker.com/reference/cli/docker/container/run/#security-configuration)
  option. [libalpm](https://gitlab.archlinux.org/pacman/pacman/-/blob/54d9411/lib/libalpm/sandbox.c#L58-64)
  installs the filesystem restrictions before setting that process attribute.
  The script checks it before starting pacman so its normal sandbox user
  and Landlock restrictions stay enabled.
* Increment `REVISION` and the matching install suffix checks when shipped
  code changes. Recheck release metadata, the MM plugin and the full patch
  series before refreshing the source pins. Fedora uses a local `.a22x11`
  release and Arch appends `.11` to pkgrel. Output packages are local,
  unsigned test artifacts. Keep the matching install list and hashes with
  the files.
* Phosh Mobile Settings comes from each distribution. The test selects GTK
  and wlroots portals on Fedora and the Phosh portal on Arch. A clean
  install does not cover an existing mobile desktop, upgrades of populated
  profiles, telephony hardware or the audio path. The modem
  packages build separately.

## Compatibility decisions

* Ubuntu ships both GTK 3 and GTK 4 Evince packages. Phosh's ticket-box needs
  GTK 3, called `libevince-gtk3-dev` there and `libevince-dev` on Debian 13.
* Debian 13 provides the Gcr 3 GIR in Phosh's existing `libgcr-3-dev`
  dependency. Pair it with `gir1.2-gcr-3` for the typelib. Ubuntu provides
  the GIR development package name virtually. Debian 13 needs the fdinfo fallback
  in phoc's wlls example when building against the Linux 6.12 headers.
* Phosh 0.59 breaks older portal packages. Phosh Mobile Settings requires its
  portal and the new GTK/libadwaita versions. Keep that stack in the optional
  UI chain. The core modem package does not depend on these backports.
* Stevia 0.59 requests libsoup 3.6.6 in Meson even though its package
  metadata does not specify the minimum. The Debian UI chain builds the
  pinned Ubuntu 26.04 update from source, including its distribution patches,
  before Stevia. The install check requires that backported runtime package.
  Ubuntu uses its distribution package.
* On Debian 13 enable the official trixie-backports main suite before
  using the artifact's `install.list`. Pass its entries unchanged to APT,
  including the six explicit `/trixie-backports` selectors for Wayland
  and XKB. GTK and phoc require Wayland 1.24 or newer. Phoc also requires
  xkbcommon 1.8 or newer. Both libxkbcommon-x11-0 and
  libxkbregistry0 must match libxkbcommon0 exactly.
  The other dependencies retain the target suite's normal priorities.
* Debian 13 revision 6 keeps the libpurple XMPP backend from trixie's
  Chatty 0.8.7. Its 0.8.9 build requires libpurple and uses the multiarch
  plugin directory for libjabber. Clean installation checks the shared
  libraries and the XMPP plugin without starting an account. Earlier
  Debian backports disable libpurple. Other targets keep their own defaults.
* GTK 4.22.4 requires GStreamer 1.24 upstream. For the Debian backport only,
  use the available 1.26 development package in place of Ubuntu's 1.28 build
  dependency. A changed input requirement stops the build.
* The Debian 13 portal uses the distribution's GdkPixbuf 2.42 instead of
  replacing the system's image loaders to satisfy an upstream 2.44 minimum.
  Its notification backend compiles with the 2.40 API cap. Keep the patch
  scoped to this source and revalidate it on update. This retains Debian's
  image loading behavior and does not provide the newer glycin stack.
* Both Phosh File Selector 0.2.1 and the 0.59 portal ship Cargo.lock, including
  the portal's bundled PFS project. Fetch each locked graph, compile offline,
  and reject any changed lock. The graph needs Rust 1.92 or newer. Debian uses
  trixie-backports. Ubuntu 26.04 provides the toolchain. This replaces sid-only
  Rust build packages, preserving the binary package dependencies.

The UI workflow never installs on a physical device. A separate integration
window must preserve the previous package versions, settings and histories,
test the actual shell and clients with a single modem owner, and restore the
saved package set and state on regression.

## Chatty SMS ownership

The last three Chatty patches retain the original line in v4 history, display
it in the thread and notifications, and let the user prefer a particular SMS
line. A local keyed tag identifies history rows when a SIM identifier is
available. No raw SIM or modem identifier is written to that extension.
Without a subscriber identifier, the selection and display tag last only for
the current generation. A different SIM, changed owner, changed topology,
locked modem or unavailable preferred SIM cannot authorize an automatic
fallback. MMS retains its single-modem restriction.

Run the upstream Chatty tests from a disposable checkout of 0.8.9 with the
Chatty series applied, including the history tests disabled by the Debian
packaging. Use a private test home, a memory settings backend and a private
bus. The additional test requires the built Meson target `tests/mm-account`,
compiled GLib schemas, Python D-Bus and GI modules, and a native checkout
with the opt-in `a22x-replay-bus` release test binary.

```sh
python3 -B packaging/a22x/ui/tests/test_chatty_private.py \
    "$CHATTY_BUILD" "$NATIVE_CHECKOUT"
```

The test links the actual Chatty MM, message queue, history and notification
code. It starts an isolated temporary bus, verifies the replay owner, and
exercises single and multiple origins, PIN, roaming, reuse of object paths,
service replacement, two identical incoming texts, separate notifications,
read withdrawal, explicit SMS selection, and SQLite integrity. A successful
run qualifies only this synthetic client path. Graphical interaction, audio,
radio delivery and on-device power remain separate tests.

### Standalone executable checks

On Linux, build the full Calls and Chatty executables, provider plugins and
schemas. The optional XMPP check also requires Chatty's `tests/mm-account`
target and a libpurple-enabled build. Install test dependencies in the
disposable build environment, including Xvfb, xauth, libseccomp headers, a C
compiler and Python D-Bus. Use the native replay test binary with SmsCounts.

```sh
python3 -B packaging/a22x/ui/tests/test_frontends_private.py "$NATIVE_CHECKOUT" \
    --calls "$CALLS_BUILD" --chatty "$CHATTY_BUILD" \
    --xmpp-plugins "$(pkg-config --variable=plugindir purple)"
```

The harness starts a temporary X server and separate private buses, replaces
HOME and XDG directories, clears inherited desktop connections and restricts
the test process tree to UNIX sockets. It refuses to run as root. The full
executables run in service mode with their normal defaults. Two calls must
expose their respective origin labels and disappear after synthetic hangup.
Identical SMS on different lines must create separate history entries without
calling Create or Send. The optional XMPP probe links Chatty's library, loads
the specified plugin and wraps a disconnected synthetic account both ways.
It does not sign in, access a keyring or test an existing user account.

Use `--mm-only` for a second Calls run with just MM in a new keyfile.
For legacy Chatty, omit Calls and add `--xmpp-only` to skip dual-SIM history.
Use `--program` to pin a specific test binary. These checks cover automatic
discovery in the test session. They omit desktop notifications, interactive
widgets, audio and network delivery.

Before trying the new packages, save the previous packages, Chatty database
including its WAL and settings. Stop Chatty before taking or restoring this
snapshot. Rolling back the executable leaves the additive history extension
readable by the newer client. Restore the complete snapshot for a full
rollback.

## Calls, Phosh and optional hardware adapters

Apply the files in each directory's `series` in order for generic MM support.
Both distribution recipes explicitly opt into the additional `series.a22x`
for Calls and Phosh. Omit the `adapters` entry for a generic build. The
additional series covers managed call waiting, USSD timing, optional call
audio routing and proximity. It is independent of origin discovery, voice
and SMS selection and history, and registration indicators.

Calls binds a new dial or USSD request to an available origin. It only starts
calls returned by its own CreateCall request. Its voice preference uses a
local salt and an identified subscription, separately from SMS and data.
An unidentified subscription can be preferred for the current session.
History stores a session token and the original display label. A stale
callback cannot silently select another SIM. Phosh reads the optional label
in the Calls D-Bus hints and can still show calls from older services.
Registration and roaming are visible even when the signal reading is stale.

For a headless client check, build Calls 51.1 and Phosh 0.59 with tests
enabled, compile their GLib schemas, and build the opt-in native replay
service. Use a disposable environment with the development dependencies
of both clients, Ninja, Xvfb, Python D-Bus and GI modules. The private
replay program must support `VoiceCounts` and mark a locally rejected
outgoing draft as terminated. Pass the directories containing the Meson
build outputs and the native source tree.

```sh
xvfb-run -a -s "-screen 0 1280x720x24 -extension GLX" \
    python3 -B packaging/a22x/ui/tests/test_calls_phosh_private.py \
    "$CALLS_BUILD" "$PHOSH_BUILD" "$NATIVE_CHECKOUT"
```

The test reuses the link commands for `tests/application` and
`tests/test-notification-frame`. It compiles temporary clients, isolates
both buses and user data, and checks each line through real GTK widgets,
D-Bus objects and SQLite. It tests incoming and outgoing calls, a draft
created by a different client, PIN, hotplug, service replacement and
roaming. CallAudio is intentionally absent. Audio routing, hardware sensor
behavior, on-device interaction and radio calls need separate verification.

With the optional A22x adapter, Calls binds speaker, mute and Bluetooth
controls to the unique owner of the current MM call. Removing that call or
replacing its owner disables the old controls, including when a new call
reuses the same path. Ordinary calls continue to use libcallaudio. This
change starts in Debian revision 7, Ubuntu revision 6 and native revision 2.

For the separate audio control check, use a Calls build with `series.a22x`
applied and the isolated frontend test dependencies above, plus Python GI.
Run as an unprivileged user with the repository's CallAudio relay available.

```sh
python3 -B packaging/a22x/ui/tests/test_audio_private.py \
    "$CALLS_BUILD" "$NATIVE_CHECKOUT"
```

The test drives a real GTK call display with a synthetic call and private
D-Bus controllers. It checks partial capabilities, in-flight operations,
call removal, path reuse, owner replacement and fallback through the
standard relay. The process tree can open only UNIX sockets. The test
checks commands and widget state. It cannot verify sound or routing on a
physical device.

To exercise persistent voice and SMS preferences together, also build
Chatty's `tests/mm-account` and schemas. Append
`--chatty-build "$CHATTY_BUILD" --program "$PRIVATE_REPLAY"` to
`test_calls_phosh_private.py`. The replay binary must support `--synthetic-subscriptions` and
`SmsCounts`. The two clients share a file-backed GSettings profile in a
marked temporary home. The test restarts the applications and service,
reverses discovery order, removes the saved subscriptions, clears identifiers
on reused paths and checks independent selection and clearing of both
preferences. The saved identifiers must be opaque. The preference scenarios
admit no calls, message drafts or sends. Earlier scenarios still cover
in-memory settings and anonymous subscriptions. With empty operator and SIM
identifiers the session defaults are lost on restart as required. Separate
error cases start with one synthetic request per line while the service
prefers the other line. The tests check exact method counts, one error per
failed operation and no fallback. After a definitive rejection a new
explicit dial can use the other line. An unknown result retains the
original receipt and blocks even an explicit second dial until resolution.

The shared radio test keeps both clients running. While one line owns an
active call, the other line receives a dial refusal and the MM InProgress
error on SMS. Neither client retries when the call ends. Both directions
must allow a subsequent explicit dial.

Before an on-device trial, stop Calls and snapshot its settings and complete
records directory, including any WAL. The version 3 schema adds nullable
line columns. The version 2 client can read the original fields. A full
rollback restores the old packages, complete directory and settings together.

### Secondary SIM locks

[ModemManager 1.24.2](https://github.com/linux-mobile-broadband/ModemManager/blob/1.24.2/src/mm-iface-modem.c#L3475-L3483)
allows an operational SIM to report PIN2 or PUK2. Calls, Chatty and Phosh
preserve the registration state for these locks. A primary PIN or PUK
still makes that origin unavailable. The backend decides whether to
permit each call or SMS, including fixed-dialling restrictions.

The private test programs use `secondary-lock.h` to replace only the
local synthetic proxies' cached `UnlockRequired` values before discovery.
The independent replay process stays registered on both lines. The tests
exercise secondary and primary locks together, check both Phosh states
and confirm that no calls, SMS or data profile changes occur. These
checks do not issue PIN commands or test physical SIMs.

## Calls and in-call tones

The ModemManager provider owns a reference to the call for each pending
DTMF reply. This keeps the hangup control working after keypad input
and lets the operator close the call while a reply is pending.
The provider reads a changed caller ID from the call proxy.
Run `meson test -C _build mm-call --print-errorlogs` in the patched
Calls tree to exercise both paths on a private D-Bus instance.

## Routing, lock screen and message status

The mobile UI can use two published ModemManager objects that exchange
the data role. The shell follows the connected bearer for its data
indicator. A single modem with two switchable slots exposes one active
line at a time. When the service disappears the shell clears the stale
line and waits for fresh registration information.

A call on the lock screen uses the audio controls exported by the Calls
instance that owns that call. Both lines can offer Bluetooth, speaker
and mute when the audio service provides the corresponding route.
Switching a route still requires a working device and audio backend.
After a call swap, the lock screen follows the active call. Each call
has its own display so keypad input cannot carry over to another call.
Calls releases SIP media resources at disposal and frees the last
plugin and codec lists when its settings object is finalized.
The dial pad keeps its right column visible at a width of 360 pixels
with a 20 pt font at 96 dpi. The voicemail summary can use three lines.

Calls rechecks the selected line before placing a call or opening an
SMS reply. The reply opens as a draft. Chatty distinguishes delivery
reports using the line and message context. A sent message can remain
unconfirmed when the network does not supply a final report.

## Dual-SIM labels and choices

The package revision is 15 for Debian and 14 for Ubuntu. Fedora uses
`.a22x11` and Arch appends `.11` to pkgrel. All four UI
projects name a line "SIM n · Operator" and use the short "SIM n" where
space is tight (call history, message bubbles, conversation list, the
SIM button of Chats). The number is the primary slot when the modem
reports two or more SIM slots. A service that publishes one modem object
per SIM without slots may end the model with "SIM n" (the older A22x
service: "MT6833 · SIM 2"); that digit is used. Calls, Chats and the SIM
contacts helper give the remaining line of two the lowest free number in
natural object path order. Settings numbers a line only when the other
line has a known number. The operator is the SIM's service provider name,
else the registered network, else none. The model is not shown when a
SIM number or operator is known. Labels follow slot, model and operator
changes; an operator that the SIM reports minutes after startup updates
the labels live. No label contains a subscriber number or identifier.
None of this needs the A22x service; it reads only ModemManager
properties.

Calls ignores modem interfaces that libmm-glib has no introspection data
for, such as the A22x extensions. Calls 51.1 dereferenced the missing
data and crashed at start (fixed in patch 0021, Debian 9, Ubuntu 8,
native revision 4).

Calls asks for the line like a dual-SIM phone. A dial from the dial
pad, history, contacts or a `tel:` link without a usable line choice
opens "Call With" with one button per available line and "Remember this
choice". The window menu has "SIM for Calls" with "Ask every time" and
one entry per line. It writes the existing voice line preference. A call
back from the history uses the line of that call while it is present
(same Calls session). Otherwise it asks and never uses the default line
in its place. A line that disappears while the dialog is open is never
replaced by another.

Chats shows a SIM button left of the send button in every SMS
conversation, including a new one, when two lines are available. It
preselects the line the conversation arrived on, else the preferred SMS
line. The choice lasts for the conversation in the current session.

Settings uses adaptive `AdwDialog` windows for SIM lock, network mode
and network selection. Turning on mobile data on a line that is not the
data line asks "Use SIM n · Operator for mobile data?". The confirmation
changes the data line exactly like the data line selector (NM route and
DNS priorities) and then enables the line's profile. The A22x service
moves data by this preference and refuses a bare activation of the other
line. ModemManager core errors are shown as readable, translated text.
Ukrainian translations cover the new strings of all four series. The
upstream Ukrainian "2G, 3G, 4G? 5G" typo is fixed.

### SIM card contacts

Chatty installs `chatty-sim-contacts` in its libexec directory and the
autostart entry `sm.puri.Chatty-sim-contacts.desktop`. The optional
modem service publishes `/org/a22x/SimPhonebook/<slot>` on its bus name
with `org.a22x.SimPhonebook1` (`List () -> a(ss)`, properties `Slot`,
`Modem`, `Revision`) while the SIM's modem exists. These objects are not
in the object manager; the helper probes the paths, follows their
`PropertiesChanged` and checks again when modems change. It keeps one
Evolution Data Server
address book per SIM named like the line, for example "SIM 1 · Operator".
Calls and Chats show these contacts through EDS. The book is rewritten
from the SIM when the entries change; edits made to it locally are lost
at the next change. Only a SHA-256 digest of the entries is stored in
`$XDG_STATE_HOME/chatty/sim-contacts.ini`. Without the interface, or
when the service denies `List` to the user, the helper stays idle and
creates nothing. To undo, stop the helper and delete
`~/.config/evolution/sources/a22x-sim-contacts-slot*.source`.

### Порівняння з Android

Зроблено зараз:

* Мітки ліній «SIM 1 · Оператор» / «SIM 2 · Оператор» з SIM у Settings,
  Calls, Chatty, сповіщеннях і вхідному дзвінку Phosh (мітку дає Calls).
* Вибір SIM при дзвінку («Дзвонити з», «Запам'ятати вибір») і
  «SIM для дзвінків: Питати щоразу / SIM 1 / SIM 2» у меню Calls.
* Позначка «SIM n» в історії дзвінків; передзвін з тієї самої SIM, а
  якщо її немає — питання (без тихої підміни).
* Перемикач SIM біля кнопки надсилання в Chatty, відповідь із SIM,
  на яку прийшла розмова; «SIM n» у списку розмов і біля повідомлень.
* Типова SIM для SMS (наявна з 0007) і для даних (Settings), запит
  «Використовувати SIM n для мобільних даних?».
* Контакти з SIM-карток як окремі адресні книги (через службу модема).

Ще не зроблено:

* Власні імена й кольори SIM (SIM-менеджер Android), увімкнення і
  вимкнення окремої SIM, автоматичне перемикання даних під час дзвінка.
* Типова SIM для конкретного контакту і «Подзвонити з іншої SIM» у
  картці контакту; збереження SIM розмови Chatty між сеансами.
* Передзвін з тієї самої SIM після перезапуску Calls: історія зберігає
  мітку, але не постійний ідентифікатор лінії.
* Цифри 1/2 біля індикаторів сигналу в рядку стану Phosh (зараз
  оператор лише в підказці) і окремі VoLTE/VoWiFi на кожну SIM.
* Вибір SIM для MMS при двох лініях; запис контактів на SIM.
* Підказка в Settings, що 5G працює лише на SIM для даних.

## Synthetic rollback check

Prepare a previous and current source tree for each app. Previous versions
tested include trixie's Calls 48.2-1 and Chatty 0.8.7-2, as well as Calls
51.1 through patch 0008 and Chatty 0.8.9 through 0004. For the current
version apply the generic series. Build Meson's `tests/history` in both
Chatty trees. The older Debian 0.8.7 tree disables this test, so build
`tests/mm-account` there to link the same library. Use a disposable environment with
the build dependencies of both applications, including GOM, Python,
Ninja, gsettings and glib-compile-schemas.

```sh
python3 -B packaging/a22x/ui/tests/test_ui_rollback.py \
    "$PREVIOUS_CALLS_SOURCE" "$CURRENT_CALLS_SOURCE" \
    "$PREVIOUS_CHATTY_BUILD" "$CURRENT_CHATTY_BUILD"
```

This stages two sets of history readers, writers and schemas under a
temporary prefix. Both versions use the applications' own history code.
The check saves both databases including committed WAL data, shared
memory and keyfile settings, opens the upgraded history with both
versions, rejects a corrupt snapshot, and verifies a byte-identical
restoration before opening it with the older clients. It keeps the
post-upgrade state separate throughout recovery. No system package
manager, real user database, desktop service or phone is involved.
The arm64 container install and the on-device rollback remain separate
checks. For a live rollback, save new records separately before restoring
a snapshot to avoid losing calls or messages received after the backup.

## GNOME Settings WWAN panel

The optional UI recipes append the distribution's own Control Center and
data package. Both chains use version 50.3 with their own distribution
patches. The GTK 4.22.4 package declares a conflict with Control Center
versions older than 1:50~. The Debian chain therefore pins three Debian
source snapshots for Blueprint Compiler 0.20.4, GSettings Desktop Schemas
50.1 and Control Center 50.3. The 48.4 patches remain available for the
older GTK stack separately. Do not mix the new stack with GNOME Shell
versions below 49 or an incompatible GNOME portal. For a populated
Mobian system first simulate the transaction against that system's
current packages and reject removals. The unversioned
`gnome-control-center` directory targets upstream 51.2.1. All three share
the profile update code and require libnm 1.44 or later for version IDs.
These patches have no fixed modem number, device identifier or required
vendor extension.

Lines read "SIM n · Operator" (see "Dual-SIM labels and choices" below).
Without a reported slot, a unique model or operator remains the label and
ambiguous names use session-local line numbers. An MM object path or its
discovery order alone does not identify a physical slot. PIN prompts and data selection use
the same display labels as the device pages. Each SIM uses one profile:
the one active on the SIM's NetworkManager device, also without
`gsm.sim-id`; else the most recently used (`connection.timestamp`)
candidate not active on the other modem; else a SIM-bound one with
autoconnect; else the first SIM-bound one. Candidates are profiles bound
to the SIM or to no SIM. Data on/off changes autoconnect on that profile
only, acts only on that SIM's modem and never reactivates a profile that
is already up. An explicit data
preference sets 1040/115 on that profile of the chosen line and 1050/120
on every other profile bound to either SIM, so a stale provider wizard
profile never wins. Equal priorities require a choice.
The panel promotes the requested profile before demoting others. Writes
are separate, version-checked operations. A partial failure can leave
equal priorities. Inspect the displayed result before selecting again.
The panel does not call ActivateConnection or Disconnect for this change.
NetworkManager retains its normal autoconnect policy. Existing bearers
can keep their previous routing until a new connection.

For a modem without a NetworkManager device, roaming is editable only on
a unique visible, saved, inactive GSM profile with matching bindings.
A device-only binding belongs to the modem. It does not identify a SIM
after replacement. Save the original NetworkManager profiles and their
activation state before a live test. A package downgrade alone cannot
undo deliberate changes to profile preferences.

Build the panel in a disposable environment with GTK4, libadwaita, libnm,
libnma-gtk4, libmm-glib, GCR 4, polkit-gobject-1, GI and Python D-Bus,
a C compiler, pkg-config, GLib resource tools and Xvfb. Versions 50
and 51 also use blueprint-compiler. Use the private native replay test
binary with support for `--synthetic-subscriptions`.

```sh
xvfb-run -a -s "-screen 0 1280x720x24 -extension GLX" \
    python3 -B packaging/a22x/ui/tests/test_settings_private.py \
    "$PATCHED_SETTINGS_SOURCE" "$NATIVE_CHECKOUT"
```

The check links the actual WWAN panel, device pages and NetworkManager
client. It substitutes the enclosing navigation window where needed,
runs the D-Bus services in isolation and uses in-memory NM profiles.
No actual PIN is submitted. The scenarios cover reversed discovery,
single and multiple lines, PIN and reappearance, delayed or rejected
writes, ambiguous bindings, service replacement, tied priorities and
a second Settings process. Startup tests model two autoconnect profiles,
late device readiness, late availability of the second profile and a
failed first connection. Only read operations may reach NetworkManager
during this sequence. The mock reports states and does not implement
NetworkManager's internal autoconnect algorithm. This tests UI ownership and saved profiles.
It does not establish operational data bearers, route changes on the
target, a complete desktop session or cellular service.
