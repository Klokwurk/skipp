#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check sound libraries (assets/library/, the format is described in tools/make_library.py).

    python3 tools/check_library.py [FOLDER of libraries]
Exit code 1 and a line for every fault; else a line for every library.
"""
import json
import re
import sys
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1] / "assets" / "library"
LANES = ["KICK", "SNARE", "CLAP", "HATCL", "HATOP", "TOM", "RIM", "BELL"]
LICENSES = {"CC0-1.0", "GPL-3.0-only"}
KINDS = {"keys": 16, "kit": 8, "loop": 1}            # the most sounds of each
RATE, MAX_BYTES = 22050, 0x14000 - 512               # a user slot's data: 4 bits a sample
TEXT = {"id": 24, "name": 8, "title": 40, "about": 120, "author": 60, "license": 20, "source": 200, "kind": 8}


def check_library(d):
    """a library's folder -> (its library.json with "bytes", what it takes of a slot, or None; [faults])"""
    try:
        m = json.loads((d / "library.json").read_text(encoding="utf-8"))
    except (OSError, ValueError) as e:
        return None, [f"library.json: {e}"]
    if not isinstance(m, dict):
        return None, ["library.json: not an object"]
    bad = [f"{k}: 1..{n} characters" for k, n in TEXT.items() if not isinstance(m.get(k), str) or not 0 < len(m[k].strip()) <= n]
    bad += [f"unknown field {k}" for k in m.keys() - TEXT.keys() - {"files"}]
    if bad:
        return None, bad
    if m["id"] != d.name or not re.fullmatch(r"[a-z0-9][a-z0-9-]*", m["id"]):
        bad.append("id: the folder's name, a-z 0-9 -")
    if not re.fullmatch(r"[A-Z0-9][A-Z0-9 .+&-]*", m["name"]):
        bad.append("name: capitals and digits")
    if m["license"] not in LICENSES:
        bad.append(f"license: one of {', '.join(sorted(LICENSES))}")
    if not m["source"].startswith("https://"):
        bad.append("source: an https address")
    files = m.get("files")
    if m["kind"] not in KINDS or not isinstance(files, list) or not 0 < len(files) <= KINDS[m["kind"]] \
            or not all(isinstance(f, dict) for f in files):
        return None, bad + [f"kind {m['kind']}: {KINDS} and as many files at most"]
    place = {"keys": "root", "kit": "lane", "loop": None}[m["kind"]]
    seen, total = set(), 0
    for f in files:
        name = f.get("file")
        if not isinstance(name, str) or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]*\.wav", name):
            bad.append(f"file {name!r}: letters, digits, _ -, .wav")
            continue
        if f.keys() != ({"file", place} if place else {"file"}):
            bad.append(f"{name}: needs {place or 'only file'}")
        elif place == "root" and not (type(f["root"]) is int and 0 <= f["root"] <= 127):
            bad.append(f"{name}: root 0..127")
        elif place == "lane" and f["lane"] not in LANES:
            bad.append(f"{name}: lane one of {', '.join(LANES)}")
        for key in ("file", place):
            if key and (key, str(f.get(key))) in seen:
                bad.append(f"{name}: {key} {f.get(key)} twice")
            seen.add((key, str(f.get(key))))
        try:
            with wave.open(str(d / name), "rb") as w:
                if (w.getnchannels(), w.getsampwidth(), w.getframerate()) != (1, 2, RATE):
                    bad.append(f"{name}: mono, 16 bit, {RATE} Hz")
                n = len(w.readframes(w.getnframes())) // 2
                if not n:
                    bad.append(f"{name}: empty")
                total += (n + 1) // 2
        except (OSError, EOFError, wave.Error) as e:
            bad.append(f"{name}: {e}")
    extra = {p.name for p in d.iterdir()} - {f.get("file") for f in files if isinstance(f.get("file"), str)} - {"library.json"}
    bad += [f"{x}: not in library.json" for x in sorted(extra)]
    if total > MAX_BYTES:
        bad.append(f"too long: {total} of {MAX_BYTES} bytes ({total * 2 / RATE:.1f} s of {MAX_BYTES * 2 / RATE:.1f} s)")
    return (None if bad else {**m, "bytes": total}), bad


def check_all(root=ROOT):
    """every library under root -> ([library.json], [faults])"""
    libs, bad = [], []
    for d in sorted(p for p in root.iterdir() if p.is_dir()):
        m, b = check_library(d)
        bad += [f"{d.name}: {x}" for x in b]
        if m:
            if any(x["name"] == m["name"] for x in libs):
                bad.append(f"{d.name}: the name {m['name']} is taken")
            libs.append(m)
    return libs, bad


if __name__ == "__main__":
    found, faults = check_all(Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT)
    for x in found:
        print(f"{x['id']}: {x['name']}, {x['kind']}, {len(x['files'])} sounds, {x['bytes'] / 1024:.1f} KiB, {x['license']}")
    for x in faults:
        print("FAULT", x)
    raise SystemExit(1 if faults else 0)
