#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The GTK-free icon pipeline: theme lookup in Python (shell/launcher_icons.py) and C (ui/icon_theme.h) agree on a
fixture theme (index.theme, Inherits, hicolor, Fixed / Scalable / Threshold directories, scales, pixmaps), desktop.py
returns icon files instead of pixels, and the C raster draws SVG and PNG at the exact size with a real filter.

  test_icon_pipeline.py [--tool ui/.wayland-shell/icon-pipeline-test]   (built by `make -C ui icon-pipeline-test`)
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "shell"))

SVG = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48" width="48" height="48">'
       '<rect x="4" y="4" width="40" height="40" rx="8" fill="#3050e0"/>'
       '<circle cx="24" cy="24" r="10" fill="#ffffff"/></svg>')


def png(path, size, color):
    from PIL import Image, ImageDraw
    image = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    ImageDraw.Draw(image).ellipse((size // 8, size // 8, size - size // 8 - 1, size - size // 8 - 1), fill=color)
    path.parent.mkdir(parents=True, exist_ok=True)
    image.save(path)


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


def fixture(root):
    """Two themes over hicolor: Child inherits Parent; Parent has Fixed, Threshold, Scalable and @2 directories."""
    icons, share = root / "share/icons", root / "share"
    write(icons / "Child/index.theme", "[Icon Theme]\nName=Child\nInherits=Parent\nDirectories=32x32/apps\n\n"
          "[32x32/apps]\nSize=32\nType=Fixed\n")
    write(icons / "Parent/index.theme", "[Icon Theme]\nName=Parent\nInherits=hicolor\n"
          "Directories=16x16/apps,48x48/apps,scalable/apps,24x24/apps\nScaledDirectories=48x48@2/apps\n\n"
          "[16x16/apps]\nSize=16\nType=Fixed\n\n[48x48/apps]\nSize=48\nType=Threshold\nThreshold=4\n\n"
          "[24x24/apps]\nSize=24\n\n[48x48@2/apps]\nSize=48\nScale=2\nType=Fixed\n\n"
          "[scalable/apps]\nSize=64\nMinSize=56\nMaxSize=512\nType=Scalable\n")
    write(icons / "hicolor/index.theme", "[Icon Theme]\nName=Hicolor\nDirectories=48x48/apps,128x128/apps\n\n"
          "[48x48/apps]\nSize=48\nType=Threshold\n\n[128x128/apps]\nSize=128\nType=Threshold\n")
    png(icons / "Child/32x32/apps/child-only.png", 32, (200, 40, 40, 255))
    png(icons / "Child/32x32/apps/shared.png", 32, (200, 40, 40, 255))
    png(icons / "Parent/16x16/apps/shared.png", 16, (40, 200, 40, 255))
    png(icons / "Parent/48x48/apps/shared.png", 48, (40, 200, 40, 255))
    png(icons / "Parent/48x48@2/apps/shared.png", 96, (40, 40, 200, 255))
    png(icons / "Parent/24x24/apps/small.png", 24, (90, 90, 90, 255))
    write(icons / "Parent/scalable/apps/vector.svg", SVG)
    png(icons / "Parent/48x48/apps/vector.png", 48, (90, 90, 90, 255))
    png(icons / "hicolor/128x128/apps/deep.png", 128, (10, 120, 200, 255))
    png(icons / "hicolor/48x48/apps/deep.png", 48, (10, 120, 200, 255))
    png(share / "pixmaps/legacy.png", 40, (120, 60, 10, 255))
    write(share / "applications/org.example.Viewer.desktop",
          "[Desktop Entry]\nType=Application\nName=Example Viewer\nExec=true\nIcon=vector\nStartupWMClass=ExampleViewer\n")
    return share


CASES = [  # name, size, scale
    ("child-only", 32, 1), ("shared", 32, 1), ("shared", 16, 1), ("shared", 48, 1), ("shared", 51, 1),
    ("shared", 48, 2), ("shared", 20, 1), ("small", 24, 1), ("small", 25, 1), ("vector", 96, 1), ("vector", 48, 1),
    ("vector", 30, 1), ("deep", 128, 1), ("deep", 72, 1), ("deep", 40, 1), ("legacy", 48, 1), ("missing", 48, 1),
]


def canonical_atlas(tool, work):
    assets = ROOT / "ui/materials/icons/scalable"
    index = json.loads((assets / "index.json").read_text())
    bindings = json.loads((assets / "runtime-bindings.json").read_text())
    palette = index["palette"]
    names = {record["name"] for record in index["icons"]}
    assert len(names) == len(index["icons"]) == 183
    for record in index["icons"]:
        name = record["name"]
        geometry = json.loads((assets / record["geometry"]).read_text())
        svg = ET.parse(assets / f"svg/{name}.svg").getroot()
        assert geometry["name"] == name and geometry["view_box"] == index["view_box"]
        assert svg.attrib["viewBox"] == "0 0 48 48"
        for layer, group in zip(geometry["layers"], svg, strict=True):
            assert group.attrib["data-optical-role"] == layer["role"], name
            assert float(group.attrib["data-thickness"]) == layer["height"], name
            assert float(group.attrib["opacity"]) == layer["opacity"], name
            pigment = palette.get(layer["pigment"], layer["pigment"])
            colors = {value for shape in group.iter() for key, value in shape.attrib.items()
                      if key in ("fill", "stroke") and value != "none"}
            assert colors == {pigment}, (name, colors, pigment)
    for mapping in ("native_labels_to_artwork", "legacy_path_to_artwork", "short_aliases", "theme_aliases"):
        assert set(bindings[mapping].values()) <= names, mapping
    browser = assets / "svg/browser.svg"
    assert browser.read_bytes() == (assets / "svg/gtk-compass.svg").read_bytes()
    assert not list((ROOT / "ui/materials/icons/compact").glob("png/*/browser.png"))
    assert not list((ROOT / "ui/materials/icons/compact").glob("png/*/gtk-compass.png"))
    output = work / "portal.rgba"
    for logical in (16, 24, 32, 48, 64):
        for scale in (1, 1.25, 1.5, 2):
            pixels = round(logical * scale)
            subprocess.run([tool, "raster", browser, str(pixels), output], check=True, timeout=10)
            data = output.read_bytes()
            assert len(data) == 4 * pixels * pixels
            def at(x, y):
                offset = 4 * (int(y * pixels / 48) * pixels + int(x * pixels / 48))
                return data[offset:offset + 4]
            assert at(15, 29)[3] == at(35, 29)[3] == 0, (logical, scale)
            red, green, blue, alpha = at(41, 34)
            assert red > green > blue and alpha >= 120, (logical, scale, at(41, 34))
    print("ok   183 canonical geometries and pigments, Browser openings at 20 size and scale combinations")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--tool", type=Path, default=ROOT / "ui/.wayland-shell/icon-pipeline-test")
    args = parser.parse_args()
    tool = args.tool.resolve()
    assert tool.is_file(), f"build it first: make -C ui icon-pipeline-test ({tool})"
    failures = 0
    with tempfile.TemporaryDirectory(prefix="icon-pipeline-") as temporary:
        root = Path(temporary)
        share = fixture(root)
        home = root / "home"
        home.mkdir()
        env = dict(os.environ, HOME=str(home), XDG_DATA_HOME=str(home / ".local/share"), XDG_DATA_DIRS=str(share),
                   XDG_CONFIG_HOME=str(home / ".config"), MAINLINE_ICON_THEME="Child", GSETTINGS_BACKEND="memory")
        os.environ.update(env)
        import launcher_icons
        theme = launcher_icons.IconTheme()
        icons = share / "icons"
        expected = {
            ("child-only", 32, 1): icons / "Child/32x32/apps/child-only.png",
            ("shared", 32, 1): icons / "Child/32x32/apps/shared.png",          # the theme before its parent
            ("shared", 16, 1): icons / "Child/32x32/apps/shared.png",          # Child has a shared: closest in Child
            ("small", 24, 1): icons / "Parent/24x24/apps/small.png",           # Threshold default 2
            ("small", 25, 1): icons / "Parent/24x24/apps/small.png",
            ("vector", 96, 1): icons / "Parent/scalable/apps/vector.svg",      # Scalable covers 56..512
            ("vector", 48, 1): icons / "Parent/48x48/apps/vector.png",         # an exact match beats the scalable
            ("deep", 128, 1): icons / "hicolor/128x128/apps/deep.png",          # inherited hicolor
            ("deep", 72, 1): icons / "hicolor/48x48/apps/deep.png",             # closest: 48 is 24 away, 128 is 56
            ("legacy", 48, 1): share / "pixmaps/legacy.png",                   # /usr/share/pixmaps fallback
            ("missing", 48, 1): None,
        }
        for name, size, scale in CASES:
            found = theme.lookup(name, size, scale)
            c = subprocess.run([tool, "lookup", name, str(size), str(scale)], env=env, capture_output=True, text=True,
                               timeout=20, check=True).stdout.strip() or None
            python = str(found) if found else None
            want = expected.get((name, size, scale))
            ok = python == c and (want is None and (name, size, scale) not in expected or
                                  python == (str(want) if want else None))
            print(f"{'ok  ' if ok else 'FAIL'} {name} {size}@{scale}: python={python} c={c}")
            failures += not ok
        # a desktop entry by its ID, by StartupWMClass, and an unknown app_id falling back to the generic icon name
        for app_id in ("org.example.Viewer", "ExampleViewer"):
            out = subprocess.run([tool, "app", app_id, "96"], env=env, capture_output=True, text=True, timeout=20,
                                 check=True).stdout.split("\n")
            ok = out[0] == "org.example.Viewer.desktop" and out[1] == "Example Viewer" and out[2].endswith("vector.svg")
            print(f"{'ok  ' if ok else 'FAIL'} app {app_id}: {out[:3]}")
            failures += not ok
        # desktop.py: catalog and window-icons give files, never pixels
        result = subprocess.run([sys.executable, "-B", ROOT / "shell/desktop.py", "--output", root / "catalog.json",
                                 "catalog", "--icons", "--limit=24"], env=env, capture_output=True, text=True, timeout=60)
        catalog = json.loads((root / "catalog.json").read_text()) if (root / "catalog.json").exists() else {}
        viewer = next((app for app in catalog.get("apps", []) if app["id"] == "org.example.Viewer.desktop"), {})
        ok = result.returncode == 0 and viewer.get("icon_path", "").endswith("vector.svg") and \
            not any("icon_rgba" in app for app in catalog.get("apps", []))
        print(f"{'ok  ' if ok else 'FAIL'} desktop.py catalog --icons: {viewer} rc={result.returncode} {result.stderr[-300:]}")
        failures += not ok
        result = subprocess.run([sys.executable, "-B", ROOT / "shell/desktop.py", "--output", root / "icons.json",
                                 "window-icons", "ExampleViewer"], env=env, capture_output=True, text=True, timeout=60)
        icons_json = json.loads((root / "icons.json").read_text()) if (root / "icons.json").exists() else {}
        entry = (icons_json.get("icons") or [{}])[0]
        ok = result.returncode == 0 and entry.get("icon_path", "").endswith("vector.svg") and "icon_rgba" not in entry
        print(f"{'ok  ' if ok else 'FAIL'} desktop.py window-icons: {entry}")
        failures += not ok
        # no GTK in the helper's process
        probe = subprocess.run([sys.executable, "-B", "-c",
                                "import sys; sys.path.insert(0, %r); import launcher_icons, desktop; "
                                "print(sorted(m for m in sys.modules if m.startswith(('gi.repository.Gtk', "
                                "'gi.repository.Gdk'))))" % str(ROOT / "shell")],
                               env=env, capture_output=True, text=True, timeout=30)
        ok = probe.returncode == 0 and probe.stdout.strip() == "[]"
        print(f"{'ok  ' if ok else 'FAIL'} no Gtk/Gdk modules: {probe.stdout.strip()} {probe.stderr[-200:]}")
        failures += not ok
        # the raster: SVG at exact sizes, PNG shrunk and grown with a filter
        from PIL import Image
        for path, size in ((icons / "Parent/scalable/apps/vector.svg", 36), (icons / "Parent/scalable/apps/vector.svg", 96),
                           (icons / "hicolor/128x128/apps/deep.png", 72), (icons / "Parent/16x16/apps/shared.png", 54)):
            out = root / f"raster-{path.stem}-{size}.rgba"
            rc = subprocess.run([tool, "raster", path, str(size), out], env=env, timeout=20).returncode
            data = out.read_bytes() if out.exists() else b""
            image = Image.frombytes("RGBA", (size, size), data) if len(data) == size * size * 4 else None
            alphas = sorted(set(image.getchannel("A").tobytes())) if image else []
            soft = [value for value in alphas if 0 < value < 255]
            ok = rc == 0 and image is not None and len(soft) >= 3
            print(f"{'ok  ' if ok else 'FAIL'} raster {path.name} at {size}: rc={rc} edge alpha levels={len(soft)}")
            failures += not ok
        rc = subprocess.run([tool, "filter"], env=env, timeout=20).returncode
        print(f"{'ok  ' if rc == 0 else 'FAIL'} filter checks rc={rc}")
        failures += rc != 0
        canonical_atlas(tool, root)
    print("icon pipeline:", "PASS" if not failures else f"{failures} FAILED")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
