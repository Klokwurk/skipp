#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""Make Skipp's site (GitHub Pages):

  index.html                  the front page (web/site/index.html), skipp.css and sea.js (one look for every page)
  firmware/skipp-N.fwsc       the package (+ LICENSE, LICENSING.md, LICENSES/: the package holds
                              JieLi SDK files under Apache-2.0, see LICENSING.md)
  webapp/installer/index.html index_pkg.html, self-contained (fm1pkg.js, fm1ota.js, metadata inlined)
  webapp/editor/index.html    editor.html (+ its fonts, conv/, and felucca_cast.wasm, the Screen tab's copy)
  sampler/                    the phone sampler (web/sampler), with protocol.js, samples.js, themes.js, skipp.css, sea.js and fonts/ above it
  saver/                      save a whole FM-1, whatever its firmware, and put it back (web/saver)
  learn/                      Learn Skipp, the manual in chapters
  try/                        the browser emulator (build/emu from web/emu/build.sh, EMU_PREVIEW=0)
  library/index.json, ID/     the sound libraries (assets/library, tools/check_library.py)
  library/                    the loops that are not in the firmware (assets/breaks), their attribution, and a zip
  manifest.webmanifest, sw.js the site kept for use without a connection (web/site)
  panel.js, fonts/            the panel's drawing and the fonts the Learn page shares, at the paths it has in web/

  web/make_site.py PACKAGE.fwsc 0.N OUT_DIR [--tested]

The package must be one made by tools/fm1pkg_make.py (Felucca's own loader, no vendor files), for the FM-1 (FM-1_7xx).
Without --tested the installer and the front page call this build a test version, and the installer asks for a tick first.
"""
import hashlib
import json
import re
import shutil
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
BLOCKS, BLK, KEEP = 20, 0x30, 0x2F
SKIFF = "2.8"                                         # the Skiff release Skipp is built on


def strip_module(src):
    src = re.sub(r"^export\s+", "", src, flags=re.M)
    return re.sub(r"^import .*?;\n", "", src, flags=re.M)


def product_of(raw):
    """the package identity: one marker byte after each of the first 20 blocks (fm1pkg.js productOf)"""
    return "".join(chr((m - i - 1) & 0xFF) for i in range(BLOCKS) if (m := raw[i * BLK + KEEP]) != 0x7D)


def release(version):
    """0.8 -> 0.8; a build before 0.8 (2.8-skipp.7) -> 7"""
    m = re.fullmatch(r"(\d+\.\d+(?:\.\d+)?)|\d+\.\d+(?:\.\d+)?-skipp\.(\d+)", version)
    if not m:
        raise SystemExit(f"version {version!r}: expected like 0.8")
    return m[1] or m[2]


def prerelease(version):
    """before Skipp 1.0: 0.8, and the builds counted 1 to 7"""
    return not re.match(r"[1-9]\d*\.", release(version))


def package(path, version):
    """our package -> (product, raw, published name)"""
    raw = Path(path).read_bytes()
    product = product_of(raw)
    if not re.fullmatch(r"FM-1_7\d\d", product):
        raise SystemExit(f"{path}: identity {product!r} is not one of our packages (FM-1_7xx)")
    if b"FELUCCA-LOADER-1" not in raw:              # Felucca loader marker: never publish a package with vendor files
        raise SystemExit(f"{path}: no Felucca loader in it; the site ships only fm1pkg_make.py packages "
                         "(a package patched from an official one carries vendor files)")
    return product, raw, f"skipp-{release(version)}.fwsc"


def main(pkg, version, out, tested=False):
    out = Path(out)
    product, raw, name = package(pkg, version)
    label = f"{release(version)}{' pre-release' if prerelease(version) else ''} (based on Skiff {SKIFF})"
    html = (HERE / "index_pkg.html").read_text(encoding="utf-8")
    lib = strip_module((HERE / "fm1pkg.js").read_text(encoding="utf-8")) + "\n" + \
        strip_module((HERE / "fm1ota.js").read_text(encoding="utf-8")) + "\n" + \
        strip_module((HERE / "fm1backup.js").read_text(encoding="utf-8")) + "\n" + \
        strip_module((HERE / "conv" / "conv.js").read_text(encoding="utf-8"))   # ((2.0) its wasm: webapp/editor/conv/
    conv = HERE.parent / "build" / "conv" / "conv.wasm"   # ((2.0, Tier B 10) the converter: web/conv/build.sh's)
    if not conv.exists():
        raise SystemExit(f"{conv}: no converter build (sh web/conv/build.sh, after the release build)")
    meta = json.dumps({"version": version, "product": product, "label": label, "untested": not tested,
                       "pkg": "../../firmware/" + name,
                       "packages": [{"product": product, "pkg": "../../firmware/" + name}]})
    for mark in ("/*LIB*/", "/*META*/"):
        if html.count(mark) != 1:
            raise SystemExit(f"index_pkg.html must contain {mark} once; update make_site.py")
    html = html.replace("/*LIB*/", lib).replace("/*META*/", meta)
    inst, ed, fw = out / "webapp" / "installer", out / "webapp" / "editor", out / "firmware"
    for d in (inst, ed, fw):
        d.mkdir(parents=True, exist_ok=True)
    for old in fw.glob("*.fwsc"):          # the current package only
        old.unlink()
    (inst / "index.html").write_text(html, encoding="utf-8")
    (fw / name).write_bytes(raw)
    lic = HERE.parent / "LICENSES"                  # the package holds JieLi SDK files (Apache-2.0): their
    (fw / "LICENSES").mkdir(exist_ok=True)          # licence travels next to it, with Felucca's own
    names = sorted(f.name for f in lic.glob("*.txt"))
    for n in names:
        shutil.copy(lic / n, fw / "LICENSES" / n)
    (fw / "LICENSES" / "index.html").write_text(    # the installer links this folder: Pages lists no folders
        '<!doctype html><meta charset="utf-8"><title>Skipp licences</title><h1>Licence texts</h1><ul>'
        + "".join(f'<li><a href="{n}">{n}</a></li>' for n in names)
        + '</ul><p><a href="../LICENSING.md">LICENSING.md</a> · <a href="../LICENSE">LICENSE (GPL-3.0)</a></p>\n',
        encoding="utf-8")
    for doc in ("LICENSE", "LICENSING.md"):
        shutil.copy(HERE.parent / doc, fw / doc)
    shutil.copy(HERE / "editor.html", ed / "index.html")
    for f in ("fukiai.ttf", "FUKIAI-LICENSE.txt", "fm1backup.js", "panel.js", "protocol.js", "samples.js", "themes.js"):   # ((2.7) panel.js: the Screen tab's panel)
        if (HERE / f).exists():
            shutil.copy(HERE / f, ed / f)
    for f in ("felucca_cast.wasm", "felucca_cast_smk.wasm"):   # ((Skiff Studio) the Screen tab's copies, an FM-1's and
        cast = HERE.parent / "build" / "cast" / f                # an SMK-37's: web/emu/build.sh's
        if cast.exists():
            shutil.copy(cast, ed / f)
    (ed / "conv").mkdir(exist_ok=True)              # ((2.0) the converter: the editor's Restore, the installer's write-back)
    shutil.copy(HERE / "conv" / "conv.js", ed / "conv" / "conv.js")
    shutil.copy(conv, ed / "conv" / "conv.wasm")
    if (HERE / "fonts").is_dir():                   # ((Skiff 1.0) the editor's Barlow Condensed, its OFL beside it)
        shutil.copytree(HERE / "fonts", ed / "fonts", dirs_exist_ok=True,
                        ignore=shutil.ignore_patterns("InterTight*"))   # (the Learn page's, not the editor's)
    shutil.rmtree(out / "sampler", ignore_errors=True)   # (Skipp) the phone sampler; the scripts it shares with the editor
    shutil.copytree(HERE / "sampler", out / "sampler")
    for f in ("protocol.js", "samples.js", "themes.js"):
        shutil.copy(HERE / f, out / f)
    shutil.rmtree(out / "saver", ignore_errors=True)     # (Skipp) the page that saves a whole FM-1 and puts it back
    shutil.copytree(HERE / "saver", out / "saver", ignore=shutil.ignore_patterns("*.mjs"))
    shutil.rmtree(out / "learn", ignore_errors=True)  # ((Skiff) Learn Skiff: ../panel.js and ../fonts/, as in web/)
    shutil.copytree(HERE / "learn", out / "learn", ignore=shutil.ignore_patterns("local"))
    shutil.copy(HERE / "panel.js", out / "panel.js")
    shutil.copytree(HERE / "fonts", out / "fonts", dirs_exist_ok=True)
    emu = HERE.parent / "build" / "emu"             # ((Skiff #18) the browser emulator: web/emu/build.sh's, ../panel.js)
    page = (emu / "index.html").read_text(encoding="utf-8") if (emu / "index.html").exists() else ""
    if f">v{version}<" not in page:
        raise SystemExit(f"{emu}: no browser build of v{version} without the preview mark "
                         "(EMU_PREVIEW=0 sh web/emu/build.sh, after the release build)")
    shutil.rmtree(out / "try", ignore_errors=True)
    shutil.copytree(emu, out / "try")
    lib = out / "library"                           # the loops SLICE's BREAK and FUNK presets look for (user slots)
    lib.mkdir(exist_ok=True)
    breaks = HERE.parent / "assets" / "breaks"
    for src, dst in (("break.wav", "BREAK.wav"), ("funk.wav", "FUNK.wav"), ("ATTRIBUTION.txt", "ATTRIBUTION.txt")):
        shutil.copy(breaks / src, lib / dst)
    with zipfile.ZipFile(lib / "skipp-library.zip", "w", zipfile.ZIP_DEFLATED) as z:
        for f in ("BREAK.wav", "FUNK.wav", "ATTRIBUTION.txt"):
            z.write(lib / f, f)
    sys.path.insert(0, str(HERE.parent / "tools"))
    from check_library import ROOT, check_all        # the sound libraries the editor's Samples tab offers
    libs, faults = check_all()
    if faults:
        raise SystemExit("assets/library: " + "; ".join(faults))
    for m in libs:
        shutil.copytree(ROOT / m["id"], lib / m["id"], ignore=shutil.ignore_patterns("library.json"))
    (lib / "index.json").write_text(json.dumps({"format": "skipp-library", "version": 1, "libraries": libs}), encoding="utf-8")
    for f in (HERE / "site").iterdir():
        if f.is_file():
            shutil.copy(f, out / f.name)
    front = (HERE / "site" / "index.html").read_text(encoding="utf-8")
    for mark, text in (("{{LABEL}}", label), ("{{RELEASE}}", release(version)), ("{{PKG}}", "firmware/" + name),
                       ("{{SHA256}}", hashlib.sha256(raw).hexdigest())):
        front = front.replace(mark, text)
    drop = ["UNTESTED" if tested else "TESTED"]     # (the front page's own word on it)
    if not prerelease(version):
        drop.append("PRE")
    for d in drop:
        front = re.sub(rf"<!--{d}-->.*?<!--/{d}-->", "", front, flags=re.S)
    (out / "index.html").write_text(front, encoding="utf-8")
    (out / ".nojekyll").write_text("")
    skip = {"sw.js", ".nojekyll"}                   # sw.js: every file of this site, and a name that changes with them
    files = sorted(p for p in out.rglob("*") if p.is_file() and p.name not in skip and ".git" not in p.parts)
    h = hashlib.sha256()
    for p in files:
        h.update(p.relative_to(out).as_posix().encode() + b"\0" + p.read_bytes())
    sw = (HERE / "site" / "sw.js").read_text(encoding="utf-8")
    urls = [re.sub(r"(^|/)index\.html$", r"\1", p.relative_to(out).as_posix()) or "./" for p in files]
    (out / "sw.js").write_text(sw.replace('"/*FILES*/"', json.dumps(urls)).replace("/*BUILD*/", h.hexdigest()[:12]),
                               encoding="utf-8")
    print(f"site: {out}: {len(files)} files, installer {len(html)} B, firmware/{name} ({len(raw)} B, {product})")


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if a != "--tested"]
    if len(args) != 3:
        sys.exit(__doc__)
    main(*args, tested="--tested" in sys.argv)
