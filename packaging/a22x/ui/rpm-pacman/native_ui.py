# SPDX-License-Identifier: MIT
"""Materialize native UI recipes from pinned Fedora and Arch sources."""

import argparse
import importlib.util
import json
import re
import subprocess
from pathlib import Path

HERE = Path(__file__).resolve().parent
ITEMS = json.loads((HERE / "sources.json").read_text())
SPEC = importlib.util.spec_from_file_location("backport", HERE.parent / "backport-build.py")
bp = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(bp)

FEDORA_KEY = "4f50a6114cd5c6976a7f1179655a4b02f577861e"
REVISION = 11
# A GTK client can connect while Xvfb resets as the preceding test closes
# its display. Keep the same server alive for the complete Phosh suite.
PHOSH_XVFB = "xvfb-run -a -s '-screen 0 1280x1024x24 -noreset'"


def replace_once(text, pattern, replacement):
    if len(re.findall(pattern, text, re.M)) != 1:
        raise ValueError(f"Unexpected packaging layout: {pattern}")
    return re.sub(pattern, replacement, text, flags=re.M)


def fedora_sources(item):
    pin = item["fedora"]
    name = pin["name"]
    version, release = pin["version"].rsplit("-", 1)
    filename = f"{name}-{pin['version']}.src.rpm"
    return [
        f"https://dl.fedoraproject.org/pub/fedora/linux/{pin['suite']}/45/Everything/source/tree/Packages/{name[0]}/{filename}",
        f"https://kojipkgs.fedoraproject.org/packages/{name}/{version}/{release}/data/signed/{FEDORA_KEY[-8:]}/src/{filename}",
    ]


def arch_sources(item):
    name = item["source"]
    pin = item["arch"]
    base = (
        f"https://gitlab.archlinux.org/archlinux/packaging/packages/{name}/-/raw/{pin['version']}"
    )
    yield "PKGBUILD", f"{base}/PKGBUILD", pin["pkgbuild_sha256"]
    yield Path(pin["source"]).name, pin["source"], pin["sha256"]
    if name == "phosh":
        yield "phosh.pam", f"{base}/phosh.pam", pin["pam_sha256"]


def fetch(urls, dest, digest):
    if not dest.exists():
        bp.checked_download(urls, dest, digest)
    if dest.is_symlink() or bp.sha(dest) != digest:
        raise ValueError(f"Unexpected input: {dest.name}")


def materialize_patches(item, target, fedora):
    result = []
    if item.get("unpatched"):
        return result
    for i, patch in enumerate(bp.patch_files(item), 1):
        output = target / f"a22x-{i:02}.patch"
        content = patch.read_bytes()
        if fedora and item["source"] == "chatty" and patch.name.startswith("0005-"):
            # Fedora's 0002-fix-history-test.patch already joins the worker
            # in Chatty itself. Never join it a second time in test_history_new.
            split = re.split(rb"(?m)(?=^@@ -)", content)
            overlapping = [h for h in split if b"@@ test_history_new (void)\n" in h]
            if (
                len(overlapping) != 4
                or sum(h.count(b"g_thread_join (worker)") for h in overlapping) != 2
            ):
                raise ValueError("Check Chatty's worker lifecycle against the new Fedora source")
            content = b"".join(h for h in split if h not in overlapping)
        output.write_bytes(content)
        result.append(output)
    if not result:
        raise ValueError("Missing UI patches")
    return result


def upgrade_recipe(text, item):
    """Fedora 45 stays at Phosh 0.57. Its own recipe builds the pinned newer release, whose archive
    brings the subprojects that Fedora unpacks from sources of their own."""
    new = item["fedora"]["upgrade"]
    version = item["fedora"]["version"].rsplit("-", 1)[0]
    text = replace_once(text, rf"^Version:(\s+){re.escape(version)}$", rf"Version:\g<1>{new['version']}")
    text = replace_once(text, r"^Source0:[^\n]+$", f"Source0: {Path(new['source']).name}")
    start = text.index("\n%prep\n") + len("\n%prep\n")
    end = start + re.search(r"^%(?:conf|build)$", text[start:], re.M).start()
    text = text[:start] + f"%setup -q -n {new['directory']}\n\n" + text[end:]
    if item["source"] == "phoc":
        # phoc 0.59 needs text-input version 2, which its own copy of wlroots 0.20 gets from patches in
        # the archive. Fedora's wlroots lacks it: build that copy into phoc, as Debian does.
        files = [f"text-input-v2/000{n}-*.patch" for n in range(1, 5)] + ["0001-*.patch"]
        apply = "".join(
            f"cat subprojects/packagefiles/wlroots/{name} | "
            "patch --batch --forward --fuzz=0 -d subprojects/wlroots-0.20.x -p1\n"
            for name in files
        )
        setup = f"%setup -q -n {new['directory']}\n"
        text = text.replace(setup, setup + apply)
        text = replace_once(
            text,
            r"^%meson -Dembed-wlroots=disabled -Dman=true$",
            "%meson -Dembed-wlroots=enabled -Dwlroots:werror=false -Dman=true --default-library=static",
        )
        text = replace_once(text, r"^%meson_install$", "%meson_install --skip-subprojects=wlroots")
        where = text.index("\n%description\n")
        names = (
            "egl gbm glesv2 hwdata lcms2 libdisplay-info libliftoff libseat vulkan xcb xcb-composite xcb-dri3 xcb-errors xcb-ewmh "
            "xcb-icccm xcb-present xcb-render xcb-renderutil xcb-res xcb-shm xcb-xfixes xcb-xinput xwayland"
        )
        extra = "BuildRequires: patch glslang\n" + "".join(f"BuildRequires: pkgconfig({n})\n" for n in names.split())
        text = text[:where] + "\n" + extra + text[where:]
    if item["source"] == "phosh":
        # The plugins of 0.59 and those of the patches; three schemas have a new name.
        lines, seen = [], set()
        groups = {
            r"%\{_libdir\}/phosh/plugins/[^/]+\.plugin": "%{_libdir}/phosh/plugins/*.plugin",
            r"%\{_libdir\}/phosh/plugins/[^/]+\.so": "%{_libdir}/phosh/plugins/*.so",
            r"%\{_libdir\}/phosh/plugins/prefs/[^/]+\.so": "%{_libdir}/phosh/plugins/prefs/*.so",
            r"%\{_datadir\}/glib-2\.0/schemas/(?:sm\.puri|mobi)\.phosh\.plugins\.[^/]+\.gschema\.xml":
                "%{_datadir}/glib-2.0/schemas/mobi.phosh.plugins.*.gschema.xml",
        }
        for line in text.splitlines():
            for pattern, glob in groups.items():
                if re.fullmatch(pattern, line):
                    line = None if glob in seen else glob
                    seen.add(glob)
                    break
            if line is not None:
                lines.append(line)
        if len(seen) != len(groups):
            raise ValueError("Unexpected file list of Phosh")
        text = "\n".join(lines) + "\n"
        where = text.index("\n%description\n")
        extra = "".join(f"BuildRequires: pkgconfig({n})\n" for n in ("dconf", "json-glib-1.0", "libpipewire-0.3"))
        text = text[:where] + "\n" + extra + text[where:]
        # Its tests put functions of their own in place of the shell's (ld --wrap), which link-time
        # optimisation goes past: eight of them stop then, the same ones pass without it.
        text = "%global _lto_cflags %{nil}\n" + text
    return text


def fedora_recipe(text, item, patches):
    name = item["fedora"]["name"]
    version, release = item["fedora"]["version"].rsplit("-", 1)
    if not re.search(rf"^Name:\s+{re.escape(name)}$", text, re.M):
        raise ValueError("Unexpected Fedora package")
    if not re.search(rf"^Version:\s+{re.escape(version)}$", text, re.M):
        raise ValueError("Unexpected Fedora version")
    if name == "chatty" and not re.search(r"^Patch2:\s+0002-fix-history-test.patch$", text, re.M):
        raise ValueError("Expected Fedora's thread lifecycle fix")
    if not re.fullmatch(r"[0-9]+[.]fc45", release):
        raise ValueError("Expected Fedora 45")
    rel = release.split(".")[0]
    if "upgrade" in item["fedora"]:
        text, rel = upgrade_recipe(text, item), "1"
    text = replace_once(text, r"^Release:[^\n]+$", f"Release: {rel}%{{?dist}}.a22x{REVISION}")
    if name == "phosh":
        # Fedora's macro adds the build parallelism (-jN). Append the
        # test-only override after macro expansion, leaving builds parallel.
        text = replace_once(
            text,
            r"^%\{shrink:LC_ALL=C\.UTF-8 xvfb-run %meson_test\}$",
            "%{shrink:LC_ALL=C.UTF-8 " + PHOSH_XVFB + " %meson_test} --num-processes 1",
        )
    if name == "calls":
        # The sounds of the keypad and of a call.
        text = replace_once(
            text,
            r"^%\{_datadir\}/glib-2\.0/schemas/org\.gnome\.Calls\.gschema\.xml$",
            "%{_datadir}/glib-2.0/schemas/org.gnome.Calls.gschema.xml\n%{_datadir}/gnome-calls/",
        )
    if name == "chatty":
        # Without a graphics card GTK warns about Vulkan, and a warning ends a test.
        text = replace_once(
            text,
            r"^LC_ALL=C\.UTF-8 xvfb-run sh <<'SH'$",
            "LC_ALL=C.UTF-8 GDK_DISABLE=vulkan xvfb-run sh <<'SH'",
        )
        # The SIM contacts helper and its session autostart entry.
        text = replace_once(
            text,
            r"^%\{_sysconfdir\}/xdg/autostart/sm\.puri\.Chatty-daemon\.desktop$",
            "%{_sysconfdir}/xdg/autostart/sm.puri.Chatty-daemon.desktop\n"
            "%{_sysconfdir}/xdg/autostart/sm.puri.Chatty-sim-contacts.desktop\n"
            "%{_libexecdir}/chatty-sim-contacts",
        )
    declarations = ["BuildRequires: patch"]
    commands = []
    for idx, patch in enumerate(patches, 400):
        declarations.append(f"Source{idx}: {patch.name}")
        commands.append(f'patch --forward --batch --fuzz=0 -p1 -i "%{{SOURCE{idx}}}"')
    where = text.index("\n%description\n")
    text = text[:where] + "\n" + "\n".join(declarations) + "\n" + text[where:]
    # %autosetup applies distribution patches before moving the bundled
    # subprojects in place. Calls needs the libcall-ui subtree before %conf.
    before = re.search(r"^%(?:conf|build)$", text, re.M).start()
    if before <= text.index("\n%prep\n"):
        raise ValueError("Missing Fedora prep stage")
    return text[:before] + "\n".join(commands) + "\n\n" + text[before:]


def arch_recipe(text, item, patches):
    name = item["source"]
    pin = item["arch"]
    version, release = pin["version"].rsplit("-", 1)
    if not re.search(rf"^pkg(?:base|name)={re.escape(name)}$", text, re.M):
        raise ValueError("Unexpected Arch package")
    if not re.search(rf"^pkgver={re.escape(version)}$", text, re.M):
        raise ValueError("Unexpected Arch version")
    text = replace_once(text, r"^arch=\(x86_64\)$", "arch=(aarch64)")
    text = replace_once(text, rf"^pkgrel={release}$", f"pkgrel={release}.{REVISION}")
    if name == "phosh":
        text = replace_once(
            text,
            r"^  xvfb-run meson test -C build --print-errorlogs$",
            f"  {PHOSH_XVFB} meson test -C build --print-errorlogs --num-processes 1",
        )
    paths = [(file, sha) for file, _, sha in arch_sources(item) if file != "PKGBUILD"]
    paths.extend((p.name, bp.sha(p)) for p in patches)
    # Use release archives with their pinned subprojects, never mutable Git
    # checkouts. Preserve Arch's dependencies, build options and split packages.
    output = "source=(\n" + "".join(f"  '{p}'\n" for p, _ in paths) + ")\n"
    output += "sha256sums=(\n" + "".join(f"  '{sha}'\n" for _, sha in paths) + ")\n\n"
    output += "prepare() {\n"
    srcdir = {"chatty": "Chatty", "gnome-calls": "calls"}.get(name, name)
    output += f"  mv '{pin['directory']}' '{srcdir}'\n  cd '{srcdir}'\n"
    for patch in patches:
        output += f'  patch --forward --batch --fuzz=0 -p1 -i "$srcdir/{patch.name}"\n'
    output += "}\n\n"
    return text[: text.index("\nsource=(") + 1] + output + text[text.index("build() {") :]


def prepare_arch(item, work):
    for name, url, sha in arch_sources(item):
        fetch([url], work / name, sha)
    pkgbuild = work / "PKGBUILD"
    patches = materialize_patches(item, work, False)
    pkgbuild.write_text(arch_recipe(pkgbuild.read_text(), item, patches))
    subprocess.run(["bash", "-n", pkgbuild], check=True)
    # Only the verified recipe's native build/runtime dependencies are needed.
    # Split packages may depend on their own siblings in package_*().
    cmd = (
        'source ./PKGBUILD; printf "%s\\n" "${depends[@]}" "${makedepends[@]}" "${checkdepends[@]}"'
    )
    deps = subprocess.check_output(["bash", "-ec", cmd], cwd=work, text=True).splitlines()
    for package in deps:
        if package and not re.fullmatch(r"[a-z0-9][a-z0-9.+-]*", package):
            raise ValueError(f"Check Arch dependency {package!r}")
    # Resolve virtual packages explicitly also provided by competing packages.
    providers = {"phosh-osk-provider": "stevia", "qrcodegen": "qrcodegen-cmake"}
    return {providers.get(package, package) for package in deps if package}


def prepare_fedora(item, work, database=None):
    urls = fedora_sources(item)
    srpm = work / Path(urls[0]).name
    fetch(urls, srpm, item["fedora"]["sha256"])
    new = item["fedora"].get("upgrade")
    args = ["--dbpath", database] if database else []
    proof = subprocess.check_output(["rpmkeys", *args, "-Kv", srpm], text=True)
    if not any(FEDORA_KEY in line.lower() and line.endswith(": OK") for line in proof.splitlines()):
        raise ValueError("Missing Fedora 45 source signature")
    print(proof, flush=True)
    source = work / "SOURCES"
    specs = work / "SPECS"
    source.mkdir()
    specs.mkdir()
    payload = subprocess.check_output(["rpm2cpio", srpm])
    subprocess.run(
        ["cpio", "-idm", "--no-absolute-filenames"], cwd=source, input=payload, check=True
    )
    if new:
        fetch([new["source"]], source / Path(new["source"]).name, new["sha256"])
    spec = source / (item["fedora"]["name"] + ".spec")
    patches = materialize_patches(item, source, True)
    (specs / spec.name).write_text(fedora_recipe(spec.read_text(), item, patches))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=("fedora-45", "archlinuxarm"))
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    dependencies = set()
    for item in ITEMS:
        if args.target != "fedora-45" and "arch" not in item:
            continue
        work = args.directory / item["source"]
        work.mkdir()
        if args.target == "fedora-45":
            prepare_fedora(item, work)
        else:
            dependencies.update(prepare_arch(item, work))
    if dependencies:
        (args.directory / "dependencies").write_text("\n".join(sorted(dependencies)) + "\n")


if __name__ == "__main__":
    main()
