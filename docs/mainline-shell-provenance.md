# Mainline Shell source provenance

The first commit imports the source set used by the desktop preview at [Mainline Recovery 5063eff](https://github.com/Dodaskot/mainline-recovery/commit/5063eff63aa484e4acd300bcb8307d0df1856def). That revision follows the signed [0.1.6 release](https://github.com/Dodaskot/mainline-recovery/releases/tag/shell-v0.1.6-preview-e455329c). The existing package name and security fingerprint carry forward.

| Source | Role in the standalone project | Notices |
|---|---|---|
| ui/ and ui/gpu/ | Shared C interface and glass renderer, compiled with the Mainline Shell Wayland target | MIT and the file-specific notices in ui/ |
| ui/wayland-protocols/ | Layer, output, input and window-management client protocols | Protocol XML copyright and license statements |
| shell/ | Wayland session and user-service adapters | MIT |
| media/a22x_media.c | Native player helper for FFmpeg and ALSA | File notice |
| terminal.py, theme_codec.py, operation_lock.py, archive_members.py, file_types.py | Shared PTY, theme and file operations | File notices and project LICENSE |
| ui/font* and related text-rendering data | Bundled open fonts and font tables | ui/LICENSE.fonts and the font provenance manifests |

The staging script installs the desktop ELF files, Sway session, user helpers, protocols and notices. The standalone build uses headers included in this repository and distribution development packages. Recovery maintenance services and images are distributed by Mainline Recovery.

The project accepts theme imports through its per-user XDG store. Theme archives and their assets belong to that external store. Public source archives are made from the committed Git tree. [Third-party notices](../packaging/mainline-shell/THIRD_PARTY.md)
