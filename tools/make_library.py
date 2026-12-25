#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Make the sound libraries in assets/library/ that the editor's Samples tab offers (needs numpy).

    python3 tools/make_library.py VCSL_CLONE VSCO_CLONE      (git clones of the two CC0 collections below)

The made files are in the tree already; this makes them again from their sources:
  https://github.com/sgossner/VCSL and https://github.com/sgossner/VSCO-2-CE   (Versilian Studios, CC0 1.0)
and MACHINE, which is computed here from sines and noise.

A library is a folder: library.json and its WAV files (22050 Hz mono, 16 bit), what one user slot holds.
  {"id", "name" (the slot's, 1..8 characters), "title", "about", "author", "license", "source",
   "kind": "keys" | "kit" | "loop", "files": [{"file", "root"} | {"file", "lane"} | {"file"}]}
  keys: 1..16 sounds with their MIDI notes, for SAMPLE and GRAIN. kit: a sound per DRUM lane. loop: one sound, for SLICE.
web/make_site.py checks every library (check_library) and lists them in the site's library/index.json.
"""
import json
import math
import shutil
import subprocess
import sys
import wave
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from sampleio import detect_hz, hz_to_midi, note_from_name, read_any_wav  # noqa: E402

DEST = Path(__file__).resolve().parents[1] / "assets" / "library"
SR = 22050
CC0 = {"author": "Versilian Studios", "license": "CC0-1.0"}
VCSL, VSCO = "VCSL", "VSCO-2-CE"

CHORD, ZITHER = "Chordophones/Composite Chordophones/", "Chordophones/Zithers/"
IDIO, PLUCKED = "Idiophones/Struck Idiophones/", "Idiophones/Plucked Idiophones/"
MEMB = "Membranophones/Struck Membranophones/"

# id: (name, title, about, repository, file pattern with {} for the note, notes as the files name them, seconds a note)
KEYS = {
    "harp": ("HARP", "Concert harp", "Plucked strings with a long ring.", VCSL,
             CHORD + "Concert Harp/KSHarp_{}_mf1.wav", ["B1", "F2", "D4", "B3", "G5", "D6"], 1.2),
    "kalimba": ("KALIMBA", "Kalimba from Tanzania", "Soft metal tines, a little buzz.", VCSL,
                PLUCKED + "Kalimba, Tanzania/MBira3_pluck_Main_{}_50_100_rr2.wav",
                ["C#2_k10", "A#2_k8", "F3_k17", "C#4_k5", "A#4_k2"], 1.2),
    "vibes": ("VIBES", "Vibraphone", "Soft mallets, warm and round.", VCSL,
              IDIO + "Vibraphone/Soft Mallets/Vibes_soft_{}_v2_rr1_Main.wav", ["F2", "C3", "G3", "D4", "A4", "E5"], 1.2),
    "marimba": ("MARIMBA", "Marimba", "Short wooden notes for busy patterns.", VCSL,
                IDIO + "Marimba/Marimba_hit_Outrigger_{}_med_01.wav", ["F1", "C2", "B2", "F3", "C4", "B4", "F5"], 0.9),
    "balafon": ("BALAFON", "Balafon", "West African gourd xylophone, dry and woody.", VCSL,
                IDIO + "Balafon/Soft Mallet/EthnicXylo_softM_{}_Mid.wav",
                ["F3_vl2_rr1", "C4_vl2_rr1", "F4_vl2_rr1", "C5_vl2_rr1", "F5_vl2_rr2"], 0.8),
    "upright": ("UPRIGHT", "Old upright piano", "A Knight upright, plainer than the built-in piano.", VCSL,
                ZITHER + "Upright Piano, Knight/Sustains/Player_vl1_rr1_{}.wav", ["F0", "F1", "F2", "F3", "F4", "F5"], 1.2),
    "psaltery": ("PSALTERY", "Plucked psaltery", "Thin bright strings, good for arpeggios.", VCSL,
                 ZITHER + "Psaltery, Bowed and Plucked/Pluck/BowedPsaltery_{}_rr1.wav",
                 ["A#3_Main_Pluck", "D4_Main_Pluck", "F#4_Main_Pluck", "A#4_Main_Pluck", "D5_Main_Pluck"], 1.3),
    "tubular": ("TUBULAR", "Tubular bells", "Big orchestral chimes with a long tail.", VCSL,
                IDIO + "Tubular Bells 1/chimes_{}.wav", ["C3_f_rr1", "G#3_ff_rr1", "E4_ff_rr2"], 2.4),
    "upbass": ("UPBASS", "Upright bass", "Plucked double bass for bass lines.", VSCO,
               "Strings/Solo Contrabass/Pizz/BKCtbss_Pizz_{}_v1_rr1.wav", ["E0", "A#0", "D1", "A1", "E2"], 1.2),
    "pizz": ("PIZZ", "Plucked violins", "A violin section, short and bouncy.", VSCO,
             "Strings/Violin Section/Pizz/VlnEns_Pizz_{}_v2_rr1.wav", ["A2", "B2", "A3", "B4"], 0.8),
}
# id: (name, title, about, {lane: (file, seconds, level)})
KITS = {
    "studio": ("STUDIO", "Studio kit", "Acoustic drums: a deep kick, tight snare, real hi-hats.", {
        "KICK": (MEMB + "Bass Drum 1/BDrumNew_hit_v5_rr1_Sum.wav", 0.7, 1.0),
        "SNARE": (MEMB + "Snare Drum, Modern 1/Snare2_HitSN_v7_rr1_Mid.wav", 0.5, 0.9),
        "CLAP": (IDIO + "Claps/Clap_rr1.wav", 0.4, 0.8),
        "HATCL": (IDIO + "Hi-Hat Cymbal/HiHat_HitC_v3_rr1_Mid.wav", 0.2, 0.5),
        "HATOP": (IDIO + "Hi-Hat Cymbal/HiHat_HitO_rr1_Mid.wav", 1.0, 0.5),
        "TOM": (MEMB + "Tom 2/Stick/TomL_HitS_v3_rr1_Mid.wav", 0.8, 0.9),
        "RIM": (MEMB + "Snare Drum, Modern 2/Snare3M_Xstick_v2_rr1_Mid.wav", 0.25, 0.7),
        "BELL": (IDIO + "Cowbells/Cowbell1_Normal_v3_rr1_Mid.wav", 0.4, 0.6)}),
    "hands": ("HANDS", "Hands", "Cajon, conga, shaker, claps and claves.", {
        "KICK": (IDIO + "Cajon/Cajon_hit1_fff_rr1.wav", 0.5, 1.0),
        "SNARE": (IDIO + "Cajon/Cajon_hit2_f_rr1.wav", 0.4, 0.9),
        "CLAP": (IDIO + "Claps/SoloClap_vl3.wav", 0.35, 0.8),
        "HATCL": (IDIO + "Shaker, Small/Mid_ShakerDouble_Down_rr1.wav", 0.25, 0.5),
        "HATOP": (IDIO + "Tambourine 1/Tamb1_Hit_v2_rr1_Mid.wav", 0.6, 0.6),
        "TOM": (MEMB + "Conga/Conga_HitN_v3_rr1_Sum.wav", 0.7, 0.9),
        "RIM": (IDIO + "Claves/Claves1_Hit_v2_rr1_Mid.wav", 0.3, 0.7),
        "BELL": (IDIO + "Agogo Bells/Agogo_High_v2_rr1_Mid.wav", 0.7, 0.6)}),
    "desert": ("DESERT", "Desert", "Frame drums and darbuka with cabasa and triangle.", {
        "KICK": (MEMB + "Frame Drum/HDrumL_Hit_v3_rr1_Sum.wav", 0.8, 1.0),
        "SNARE": (MEMB + "Darbuka/Darbuka_3_hit_vl2_rr1.wav", 0.4, 0.9),
        "CLAP": (MEMB + "Darbuka/Darbuka_4_hit_vl2_rr1.wav", 0.4, 0.8),
        "HATCL": (IDIO + "Cabasa/Cabasa1_Hit_rr1_Mid.wav", 0.25, 0.5),
        "HATOP": (IDIO + "Tambourine 1/Tamb1_Shake_rr1_Mid.wav", 0.5, 0.5),
        "TOM": (MEMB + "Frame Drum/HDrumS_Hit_v3_rr1_Sum.wav", 0.7, 0.9),
        "RIM": (MEMB + "Darbuka/Darbuka_5_hit_vl2_rr1.wav", 0.4, 0.8),
        "BELL": (IDIO + "Triangles/Triangle1_Hit_v2_rr1_Mid.wav", 1.2, 0.4)}),
}
OCTAVE = {"tubular": 1}                      # bells: the pitch heard is none of the partials, so not to be measured
LANES = ["KICK", "SNARE", "CLAP", "HATCL", "HATOP", "TOM", "RIM", "BELL"]


def resample(x, sr, to=SR):
    """x at sr -> at to: a low pass under both Nyquist limits (windowed sinc), then linear interpolation"""
    if sr == to:
        return x
    if sr > to:
        t = np.arange(-64, 65)
        h = np.sinc(t * to * 0.94 / sr) * np.blackman(129)
        x = np.convolve(x, h / h.sum(), "same")
    return np.interp(np.arange(int(len(x) * to / sr)) * sr / to, np.arange(len(x)), x)


def cut(x, seconds, sr=SR, rel=0.02):
    """from just before the sound's start, seconds at most, the last quarter faded out"""
    x = x - x.mean()
    a = max(0, int(np.argmax(np.abs(x) > rel * np.abs(x).max())) - int(sr * 0.002))
    x = x[a:a + int(seconds * sr)].copy()
    n = len(x) // 4
    x[-n:] *= 0.5 + 0.5 * np.cos(np.linspace(0, math.pi, n))
    return x


def tune(x, root):
    """x moved to its note where its partial there is up to 0.7 semitones off (thumb pianos and gourds are)"""
    n = 1 << 17
    s = np.abs(np.fft.rfft(x[1000:] * np.hanning(len(x) - 1000), n))
    a, b = (int(440 * 2 ** ((root + d - 69) / 12) * n / SR) for d in (-0.7, 0.7))
    i = a + int(np.argmax(s[a:b + 1]))
    if not a < i < b or s[i] < 0.05 * s.max():
        return x
    ratio = 2 ** ((root - hz_to_midi(i * SR / n)) / 12)
    return np.interp(np.arange(int(len(x) / ratio)) * ratio, np.arange(len(x)), x)


def write(path, x, level=1.0):
    y = np.round(x / np.abs(x).max() * level * 30000).astype("<i2")
    with wave.open(str(path), "wb") as w:
        w.setparams((1, 2, SR, len(y), "NONE", ""))
        w.writeframes(y.tobytes())


def load(clone, path):
    """a file of a clone that may be without its blobs (git clone --filter=blob:none --no-checkout)"""
    if not (clone / path).exists():
        subprocess.run(["git", "-C", str(clone), "-c", "gc.auto=0", "checkout", "-q", "HEAD", "--", path], check=True)
    sr, x = read_any_wav(clone / path)
    return resample(np.array(x), sr)


def save(ident, meta, sounds):
    d = DEST / ident
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    for (name, x, level) in sounds:
        write(d / name, x, level)
    (d / "library.json").write_text(json.dumps({"id": ident, **meta}, indent=1) + "\n", encoding="utf-8")
    print(f"{ident}: {len(sounds)} sounds, {sum((len(x) + 1) // 2 for _, x, _ in sounds) / 1024:.1f} KiB")


def keys(ident, clones):
    name, title, about, repo, pattern, notes, seconds = KEYS[ident]
    xs = [load(clones[repo], pattern.format(n)) for n in notes]
    # the collections name octaves in more than one way, and one file may be a harmonic: the pitches vote
    off = []
    for n, x in zip(notes, xs):
        c = cut(x, 3)
        off.append(round((hz_to_midi(detect_hz(list(c), SR)) - note_from_name(n)) / 12))
    octave = OCTAVE.get(ident, max(sorted(set(off)), key=off.count))
    print(f"  {ident}: octaves {off} -> {octave}")
    files = []
    for n, x in zip(notes, xs):
        root = note_from_name(n) + 12 * octave
        files.append((root, cut(x if ident in OCTAVE else tune(cut(x, seconds + 0.5), root), seconds)))
    files.sort(key=lambda f: f[0])
    names = [f"{r:03d}.wav" for r, _ in files]
    save(ident, {"name": name, "title": title, "about": about, **CC0, "source": f"https://github.com/sgossner/{repo}",
                 "kind": "keys", "files": [{"file": f, "root": r} for f, (r, _) in zip(names, files)]},
         [(f, x, 1.0) for f, (_, x) in zip(names, files)])


def kit(ident, clones):
    name, title, about, lanes = KITS[ident]
    save(ident, {"name": name, "title": title, "about": about, **CC0, "source": f"https://github.com/sgossner/{VCSL}",
                 "kind": "kit", "files": [{"file": f"{n.lower()}.wav", "lane": n} for n in LANES]},
         [(f"{n.lower()}.wav", cut(load(clones[VCSL], lanes[n][0]), lanes[n][1]), lanes[n][2]) for n in LANES])


def machine():
    """a drum machine out of sines and noise"""
    rng = np.random.default_rng(1)

    def t(s):
        return np.arange(int(s * SR)) / SR

    def sweep(s, f0, f1, k):                        # a sine falling from f0 to f1
        u = t(s)
        return np.sin(2 * math.pi * np.cumsum(f1 + (f0 - f1) * np.exp(-u * k)) / SR)

    def hiss(s, fc):                                # noise above fc
        x = rng.standard_normal(int(s * SR))
        f = np.fft.rfft(x)
        f[: int(fc * s)] *= np.linspace(0, 1, int(fc * s)) ** 4
        return np.fft.irfft(f, len(x)) / 3

    def metal(s):
        u = t(s)
        return sum(np.sign(np.sin(2 * math.pi * f * u)) for f in (317, 465, 551, 822, 1087, 1231)) / 6

    k = sweep(0.8, 190, 47, 32) * np.exp(-t(0.8) * 5.5)
    s = 0.6 * sweep(0.35, 280, 182, 40) * np.exp(-t(0.35) * 17) + 0.8 * hiss(0.35, 1500) * np.exp(-t(0.35) * 15)
    u = t(0.4)
    burst = sum(np.where(u >= a, np.exp(-(u - a) * d), 0) for a, d in ((0, 160), (0.011, 160), (0.022, 160), (0.033, 17)))
    cp = hiss(0.4, 900) * burst
    hc = (hiss(0.12, 6500) + 0.25 * np.diff(metal(0.12), prepend=0)) * np.exp(-t(0.12) * 48)
    ho = (hiss(0.7, 6500) + 0.25 * np.diff(metal(0.7), prepend=0)) * np.exp(-t(0.7) * 7)
    tm = sweep(0.55, 175, 98, 14) * np.exp(-t(0.55) * 7)
    rm = (np.sin(2 * math.pi * 1750 * t(0.09)) + 0.6 * np.sin(2 * math.pi * 460 * t(0.09))) * np.exp(-t(0.09) * 75)
    u = t(0.45)
    cb = (np.sign(np.sin(2 * math.pi * 562 * u)) + np.sign(np.sin(2 * math.pi * 845 * u))) * (0.7 * np.exp(-u * 45) + 0.3 * np.exp(-u * 9))
    cb = np.convolve(cb, np.hanning(7) / np.hanning(7).sum(), "same")
    levels = [1.0, 0.85, 0.8, 0.45, 0.45, 0.9, 0.6, 0.45]
    out = []
    for n, x, lv in zip(LANES, (k, s, cp, hc, ho, tm, rm, cb), levels):
        x[-200:] *= np.linspace(1, 0, 200)
        out.append((f"{n.lower()}.wav", x, lv))
    save("machine", {"name": "MACHINE", "title": "Drum machine", "about": "Electronic drums: long kick, crisp hats, cowbell.",
                     "author": "Skipp", "license": "CC0-1.0", "source": "https://github.com/Klokwurk/skipp", "kind": "kit",
                     "files": [{"file": f"{n.lower()}.wav", "lane": n} for n in LANES]}, out)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    where = {VCSL: Path(sys.argv[1]), VSCO: Path(sys.argv[2])}
    for i in KEYS:
        keys(i, where)
    for i in KITS:
        kit(i, where)
    machine()
