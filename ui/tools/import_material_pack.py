#!/usr/bin/env python3
"""Import the runtime subset of the Mainline Soft Glass + Mainline Luma pack into ui/materials.

The pack (0.1, 15 136 PNGs in 43 sizes, two optical variants, 140 MiB) is far
larger than the Shell needs. The renderer paints icons on its native canvas
at nx(lp) pixels (1.5x, or 2x on a 2x mobile output), the GTK chrome at lp x 1
or 2 and the compositor captions at 22 lp x 1..3. A box takes the largest
shipped size that fills 90% of it, centred and never scaled, so a sparse set of
sizes covers 16..88 px: every icon up to 44 lp at either canvas density.
This keeps:

* every artwork the Shell's hooks can draw (brand shortcuts, the sign-in
  greeter set and the Shell logo keep their own identities);
* the compact glass only, at the sizes in COMPACT: on Daylight the clear glass
  measures about 1.5:1 against the pale panes, and on the dark themes it reads
  no better than the compact glass, so it would only double the package;
* the Regular and Semibold Mainline Luma faces with their licence;
* the manifest, from which ui/tools/make_material_icon_map.py makes the map.

Usage: python3 ui/tools/import_material_pack.py PACK_DIRECTORY
"""
# SPDX-License-Identifier: MIT
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parents[1]
TARGET = ROOT / "materials"
OWN_IDENTITIES = ("shortcut-", "greeter-", "mainline-shell-logo")
# The owner supplies these two names through the same scalable vector.
SCALABLE_IDENTITIES = {"browser", "gtk-compass"}
# Each size covers itself up to 10% larger boxes: 16..17, 18..19, ... 66..73, 72..79, 80..88 px.
COMPACT = (16, 18, 20, 22, 24, 27, 30, 33, 36, 40, 44, 48, 54, 60, 66, 72, 80)
CLEAR = ()
FONTS = ("MainlineLuma-Regular.ttf", "MainlineLuma-Semibold.ttf")
# Additional exact pixel sizes of the fixed desktop Settings glyphs. Other
# surfaces keep the full sets above, with their original material assets.
SETTINGS_TILES = ("appearance-cube", "display", "nav", "speaker", "sun", "tune", "wifi")
SETTINGS_EXACT = {
    28: ("back", "close", "gtk-caption-maximize", "gtk-caption-minimize", "gtk-caption-restore", "search", "tune"),
    32: SETTINGS_TILES,
    39: SETTINGS_TILES,
    42: ("tune",),
    56: ("tune",),
    64: SETTINGS_TILES,
}
HOME_EXACT = {
    28: ("home-grid-caption", "layers"),
    42: ("home-grid-caption", "layers"),
    45: ("files", "os", "play-outline", "terminal"),
    56: ("home-grid-caption", "layers"),
}
BROWSER_EXACT = {
    28: ("display", "download", "expand", "gtk-moon", "home", "more-horizontal", "plus", "reload"),
}


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("pack", type=Path)
    pack = parser.parse_args().pack.resolve()
    manifest_path = pack / "icons/icon-manifest.json"
    manifest = json.loads(manifest_path.read_text())
    release = json.loads((pack / "RELEASE.json").read_text()) if (pack / "RELEASE.json").is_file() else {}
    names = sorted(entry["name"] for entry in manifest["icons"]
                   if not entry["name"].startswith(OWN_IDENTITIES) and entry["name"] not in SCALABLE_IDENTITIES)
    for path in (TARGET / "icons/compact", TARGET / "icons/png", TARGET / "fonts"):
        if path.exists():
            shutil.rmtree(path)
    files = {}

    def copy(source: Path, relative: str) -> None:
        destination = TARGET / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, destination)
        files[relative] = sha256(destination)

    copy(manifest_path, "icon-manifest.json")
    for variant, sizes, base in (("compact", COMPACT, "icons/compact/png"), ("clear", CLEAR, "icons/png")):
        for size in sizes:
            for name in names:
                source = pack / base / str(size) / f"{name}.png"
                if not source.is_file():
                    raise SystemExit(f"Missing {variant} {size}px artwork: {name}")
                copy(source, f"{base}/{size}/{name}.png")
    for collection in (SETTINGS_EXACT, HOME_EXACT, BROWSER_EXACT):
        for size, names_at_size in collection.items():
            for name in names_at_size:
                relative = f"icons/compact/png/{size}/{name}.png"
                copy(pack / relative, relative)
    for font in FONTS:
        copy(pack / "fonts" / font, f"fonts/{font}")
    copy(pack / "fonts/LICENSE.txt", "fonts/LICENSE.txt")
    copy(pack / "licenses/LICENSE.mainline-shell", "LICENSE.icons")
    provenance = {
        "schema": "mainline-shell.materials.v1",
        "pack": {"icons": manifest.get("family"), "version": manifest.get("version"),
                 "source_revision": manifest.get("source_revision"), "release": release},
        "selection": {"artwork": len(names), "excluded_identities": list(OWN_IDENTITIES),
                      "scalable_identities": sorted(SCALABLE_IDENTITIES),
                      "compact_px": list(COMPACT), "clear_px": list(CLEAR), "fonts": list(FONTS),
                      "settings_exact_px": {str(size): list(items) for size, items in SETTINGS_EXACT.items()},
                      "home_exact_px": {str(size): list(items) for size, items in HOME_EXACT.items()},
                      "browser_exact_px": {str(size): list(items) for size, items in BROWSER_EXACT.items()}},
        "licenses": {"icons": "MIT (LICENSE.icons)", "fonts": "Mainline Luma Font License 1.0 (fonts/LICENSE.txt)"},
        "files": files,
    }
    (TARGET / "material-provenance.json").write_text(json.dumps(provenance, indent=1, sort_keys=True) + "\n")
    total = sum((TARGET / name).stat().st_size for name in files)
    print(json.dumps({"files": len(files), "bytes": total, "artwork": len(names)}))


if __name__ == "__main__":
    main()
