#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""The UI palettes (run by tools/build.py generate()).

  gen_ui_palettes.py OUT.h [--report]

A palette is five colours: BG (background), SURF (surface: dialogs, menu rows, mixer strips),
TEXT, THEME (identity colour: values, curves, gauges, selection) and ACCENT (the one active
thing: hot knob, cursor, playhead, a sounding step). The firmware derives the rest with fixed
blends at palette_set() time (src/gfx.c, the same integer maths as mix() here):
  MID  = mix(BG, TEXT, 70 %)    labels, units, secondary text
  DIM  = mix(BG, TEXT, 42 %)    inactive, empty steps, disabled
  LINE = mix(BG, TEXT, 18 %)    1 px dividers, the faint gauge track
  SEL  = mix(BG, THEME, 80 %)   selection fill and gauge fill (the "mid" of the theme)
  TINT = mix(BG, THEME, 12 %)   a faint area (the selected drum lane)
  RAISE = mix(SURF, TEXT, 12 %) a raised area on a surface: empty step stubs, guides, the selected drum
                                lane, fader slots, button wells, chips
  KEY  = mix(BG, TEXT, 78 %)    a keycap's fill (a mid-light cushion; its label INK, unavailable: a DIM fill)
  INK  = BG: text on a selection or THEME fill
Outside the palette: REC, a fixed red; the QR code's fixed black and white; the crash screen's fixed red.
(Skiff, the review's R1) The palettes are the MENU's THEME: SKIPP (the default), HI-CON and PAPER (for reading in
bright or dim light), then SAPPHIRE, REEF, PIRATE, KELP, DUSK, HORIZON, ATARDECER, SUNSET and CALM (after Lospec's, in
the places of Skiff's CRYPT, NEON and QUARK and after them). At most sixteen: THEME CUSTOM's look is 4 bits (src/ui.c CPAL_BYTE). Saved settings name them by a
tagged id (THEME_TAG + index). Earlier ids are migrated: PAL_TAG + an index into the eleven palettes before THEME
(UI_PALETTE_MIGRATE11), and below 20 Felucca's oldest twenty (UI_PALETTE_MIGRATE20); a palette that is gone is SKIPP.
--report prints the WCAG contrast of every pairing. The tool fails (exit 1) on any miss.
"""
import argparse
import sys
from pathlib import Path



def hx(s):
    """rrggbb, as Lospec writes a colour"""
    return tuple(int(s[i:i + 2], 16) for i in (0, 2, 4))


def hxs(s):
    return [hx(c) for c in s.split()]


# name, bg, surf, text, theme, accent (8-bit RGB; stored as RGB565)
PALETTES = [
    # (Skipp) SKIPP, in the place of Skiff's grey one (a unit that had that one shows this): the sea just after sunset,
    # foam text, a ship's lantern for values and the one active thing; the tracks the layers of water, coral to dusk
    ("SKIPP",  (3, 18, 28),     (9, 38, 52),     (240, 250, 240), (255, 214, 130), (255, 186, 73)),
    ("HI-CON", (0, 0, 0),       (40, 40, 40),    (255, 255, 255), (255, 232, 0),   (0, 230, 255)),
    ("PAPER",  (244, 239, 228), (226, 218, 202), (34, 30, 24),    (10, 84, 70),    (172, 56, 8)),
    # (Skipp) after Lospec's palettes (lospec.com/palette-list/...), the first five but KELP only in colours of their own: bg, surf, text,
    # theme, accent picked here; the names here are Skipp's. Credits: LICENSING.md
    # Sand + Sapphire, by Ruminino (sand-sapphire)
    ("SAPPHIRE", hx("00084b"), hx("07147b"), hx("ffffff"), hx("ffbc02"), hx("ffee02")),
    # Coral Reef, by Xandre (coral-reef)
    ("REEF",     hx("33002b"), hx("590034"), hx("ffefbf"), hx("f2c291"), hx("f2f291")),
    # Ye Olde Pirate Modde, by Levellass, submitted by P-Tux7 (ye-olde-pirate-modde)
    ("PIRATE",   hx("000000"), hx("24303c"), hx("fcfcfc"), hx("f3e375"), hx("eb923c")),
    # KELP: seaflower15's greens, by un_deady (seaflower15), made clearer: on the FM-1's screen its own were muddy
    ("KELP",     hx("04140f"), hx("0f3a33"), hx("f2ffe0"), hx("b9ee5a"), hx("ffc24d")),
    # Pirate's Adventure, by Siegraas (pirates-adventure)
    ("DUSK",     hx("1e121f"), hx("3d2845"), hx("d4e8f7"), hx("9fa2e6"), hx("f0c56e")),
    # Four sunsets. Each has fewer bright (HORIZON, ATARDECER) or no dark colours (SUNSET, CALM) than a theme needs: those
    # missing are its own, lightened or darkened
    # Sunset horizon, by pp nn (sunset-horizon)
    ("HORIZON",   hx("02011b"), hx("240640"), hx("dbd875"), hx("c8a44f"), hx("d47a3c")),
    # Atardecer, by sebastian rodriguez (atardecer)
    ("ATARDECER", hx("0b1f2a"), hx("372a3b"), hx("ffd89a"), hx("f5ba2e"), hx("fa782d")),
    # Sunset 8, by SamRI (sunset-8)
    ("SUNSET",    hx("14142a"), hx("2a2a4c"), hx("ffff78"), hx("ffa936"), hx("ff8b6f")),
    # Calm Sunset, by Paulina Riva (calm-sunset)
    ("CALM",      hx("1f1424"), hx("3a2742"), hx("fffcf1"), hx("f9d8a1"), hx("e88fb8")),
]
SKIPP, HICON, PAPER = "SKIPP", "HI-CON", "PAPER"
# the six tracks' colours (src/gfx.c T_TRK; (Skiff phase 6) T5, T6 too): a palette not named here gives every track
# its THEME. Told apart by lightness as well as hue, and always drawn with the track's number (never the colour alone)
TRACKS = {"SKIPP": [(255, 122, 89), (45, 212, 191), (250, 204, 80), (96, 176, 255),   # coral lagoon sand sky
                    (232, 140, 220), (178, 232, 110)],                                # dusk kelp
          "SAPPHIRE": hxs("e27c00 31c9dd ffbc02 1597d5 ffee02 82f2f5"),
          "REEF": hxs("cc785c 5cccb0 f2f291 f291f2 b0cc5c ffbfef"),
          "PIRATE": hxs("eb923c 3ca6f3 f3e375 a6cf34 db7996 b2dbeb"),
          "KELP": hxs("ffc24d 3fd07a f2ffe0 a9a6ff ff8f6b b9ee5a"),
          "DUSK": hxs("b58748 79b3e0 f0c56e 8780cf 9cbf67 aed1eb"),
          "HORIZON": hxs("d47a3c d1cf5d d9604c c8a44f d0587a a878d0"),
          "ATARDECER": hxs("fa782d f5ba2e ee6a5a a2a850 d4708a b48ac0"),
          "SUNSET": hxs("ff8b6f ffd647 e67595 8c8cd8 ffa936 bc84b4"),
          "CALM": hxs("cb7ca2 f9d8a1 e1aea4 a884b8 ffecb2 c0809e")}
NTRACKS = 6
# the eleven palettes before THEME (index order: their ids PAL_TAG + index) and Felucca's oldest twenty (ids below 20)
OLD11 = ["GREY", "GREEN", "AMBER", "ICE", "VIOLET", "ROSE", "PAPER", "HI-CON", "NIGHT", "MONO", "SKIPP"]
OLD = ["GREEN", "AMBER", "CYAN", "RED", "MONO", "VIOLET", "PINK", "ICE", "WARM", "OCEAN", "DUSK", "HI-CON",
       "LIGHT", "PAPER", "SKY", "MINT", "LILAC", "ROSE", "SAND", "L-HICON"]
OLD_TO_NEW = {"HI-CON": "HI-CON", "L-HICON": "HI-CON", "PAPER": "PAPER", "LIGHT": "PAPER", "SKY": "PAPER",
              "MINT": "PAPER", "LILAC": "PAPER", "SAND": "PAPER", "ROSE": "PAPER"}   # (the twenty's ROSE was light)
OLD11_TO_NEW = {"HI-CON": "HI-CON", "PAPER": "PAPER", "SKIPP": "SKIPP"}           # the rest: SKIPP
PAL_TAG = 64                       # (before THEME) stored id = PAL_TAG + an index into OLD11
THEME_TAG = 128                    # stored id = THEME_TAG + index
REC_DARK, REC_LIGHT = (255, 72, 72), (190, 24, 40)
QR_LIGHT, QR_DARK, CRASH_BG, CRASH_INK = (255, 255, 255), (0, 0, 0), (160, 0, 0), (255, 255, 255)
PCT = {"MID": 70, "DIM": 42, "LINE": 18, "SEL": 80, "TINT": 12, "KEY": 78}
RAISE_PCT = 12                     # SURF -> TEXT


def to565(c, exact=False):
    r, g, b = c
    if r == g == b and not exact:                     # a gray stays on the RGB565 gray axis (G = 2 R)
        return ((r >> 3) << 11) | ((r >> 3) << 6) | (r >> 3)
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def from565(v):
    return ((v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31)


def cdiv(a, b):
    return a // b if a >= 0 else -((-a) // b)


def mix(a, b, pct):
    """src/gfx.c ux_mix: a + (b - a) * pct / 100 per channel, rounded"""
    out = 0
    for sh, mask in ((11, 31), (5, 63), (0, 31)):
        x, y = (a >> sh) & mask, (b >> sh) & mask
        d = (y - x) * pct
        out |= (x + cdiv(d + (50 if d >= 0 else -50), 100)) << sh
    return out


def luma(c):
    """src/gfx.c ux_luma: 0..255, integer"""
    r, g, b = c >> 11, (c >> 5) & 63, c & 31
    return (r * 255 // 31 * 54 + g * 255 // 63 * 183 + b * 255 // 31 * 19) >> 8


def lum(c565):
    def lin(v):
        v /= 255.0
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4
    r, g, b = from565(c565)
    return 0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b)


def contrast(a, b):
    la, lb = lum(a), lum(b)
    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)


def derive(p):
    name, *cols = p
    bg, surf, text, theme, accent = (to565(c) for c in cols)
    d = dict(bg=bg, surf=surf, text=text, theme=theme, accent=accent,
             mid=mix(bg, text, PCT["MID"]), dim=mix(bg, text, PCT["DIM"]),
             line=mix(bg, text, PCT["LINE"]), sel=mix(bg, theme, PCT["SEL"]),
             tint=mix(bg, theme, PCT["TINT"]), raise_=mix(surf, text, RAISE_PCT),
             key=mix(bg, text, PCT["KEY"]))
    d["ink"] = bg
    d["light"] = luma(bg) > 128
    d["rec"] = to565(REC_LIGHT if d["light"] else REC_DARK)
    return name, d


# (foreground, background, minimum contrast, why)
CHECKS = [("text", "bg", 12.0, "body text"), ("text", "surf", 9.0, "body text on a surface"),
          ("mid", "bg", 5.0, "labels"), ("mid", "surf", 4.0, "labels on a surface"),
          ("dim", "bg", 2.2, "inactive (not read)"), ("line", "bg", 1.25, "1 px dividers"),
          ("theme", "bg", 4.5, "values, curves"), ("theme", "surf", 4.5, "values on a surface"),
          ("accent", "bg", 4.5, "hot value, cursor, playhead"), ("accent", "surf", 4.5, "hot on a surface"),
          ("ink", "sel", 4.5, "text on a selection"), ("ink", "theme", 4.5, "text on a THEME fill"),
          ("sel", "bg", 1.8, "gauge fill vs track"), ("rec", "bg", 3.0, "REC (graphic)"),
          ("text", "raise_", 7.0, "text on a RAISE chip or button"), ("ink", "rec", 4.5, "text on the REC chip"),
          ("ink", "key", 4.5, "a keycap's label"), ("key", "bg", 3.0, "a keycap on the background"),
          ("key", "surf", 2.5, "a keycap on a surface"), ("ink", "dim", 1.8, "an unavailable keycap's label"),
          ("ink", "accent", 4.5, "text on the ARM badge")]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out", nargs="?")
    ap.add_argument("--report", action="store_true")
    a = ap.parse_args()
    fails = []
    assert PALETTES[0][0] == SKIPP and len(OLD) == 20 and len(OLD11) == 11 and len(PALETTES) <= 16
    rows = [derive(p) for p in PALETTES]
    for name, d in rows:
        for f, b, lim, why in CHECKS:
            c = contrast(d[f], d[b])
            if c < lim:
                fails.append(f"{name}: {f}/{b} {c:.2f} < {lim} ({why})")
        for k, t in enumerate(TRACKS.get(name, [])):   # a track colour: a lane on the background, its number on it
            t = to565(t)
            for c, lim, why in ((contrast(t, d["bg"]), 3.0, "track colour on BG"),
                                (contrast(t, d["surf"]), 3.0, "track colour on SURF"),
                                (contrast(d["ink"], t), 4.5, "the track's number on its colour")):
                if c < lim:
                    fails.append(f"{name}: track {k + 1} {c:.2f} < {lim} ({why})")
    if a.report:
        print(f"{'palette':8s} " + " ".join(f"{f}/{b}".ljust(12) for f, b, _, _ in CHECKS))
        for name, d in rows:
            print(f"{name:8s} " + " ".join(f"{contrast(d[f], d[b]):5.1f}".ljust(12) for f, b, _, _ in CHECKS))
        print("minimum  " + " ".join(f"{lim:<12.2f}" for _, _, lim, _ in CHECKS))
    if a.out:
        names = [p[0] for p in PALETTES]
        out = ["/* generated by tools/gen_ui_palettes.py: the UI palettes (5 colours each, the rest derived) */",
               "#pragma once", "#include <stdint.h>", "",
               "/* ui_pal_t {name, bg, surf, text, theme, accent} (src/gfx.c) */",
               "static const ui_pal_t UI_PALETTES[] = {"]
        for p in PALETTES:
            v = [to565(c) for c in p[1:]]
            out.append(f'    {{"{p[0]}", ' + ", ".join(f"0x{x:04x}" for x in v) + "},")
        out += ["};", "/* the six tracks' colours per palette (src/gfx.c T_TRK; a palette without its own: THEME) */",
                f"#define UI_NTRK {NTRACKS}u", f"static const uint16_t UI_TRACKS[][UI_NTRK] = {{"]
        for p in PALETTES:
            t = [to565(c) for c in TRACKS[p[0]]] if p[0] in TRACKS else [to565(p[4])] * NTRACKS
            out.append("    {" + ", ".join(f"0x{x:04x}" for x in t) + f"}},   /* {p[0]} */")
        out += ["};", f"#define UI_NPALETTES {len(PALETTES)}u",
                f"#define UI_SKIPP_INDEX {names.index(SKIPP)}u          /* Skipp's default (src/panel.c settings_init) */",
                f"#define UI_HICON_INDEX {names.index(HICON)}u          /* HI-CON, PAPER: plain, no sea (src/gfx.c ux.skipp) */",
                f"#define UI_PAPER_INDEX {names.index(PAPER)}u",
                f"#define UI_THEME_TAG {THEME_TAG}u          /* stored id = UI_THEME_TAG + index */",
                f"#define UI_PAL_TAG {PAL_TAG}u          /* before THEME: UI_PAL_TAG + an index into the eleven; below 20: "
                "Felucca's oldest */"]
        out += [f"#define UI_{k}_PCT {v}" for k, v in PCT.items()] + [f"#define UI_RAISE_PCT {RAISE_PCT}   /* SURF -> TEXT */"]
        out += [f"#define UI_REC_DARK 0x{to565(REC_DARK):04x}u", f"#define UI_REC_LIGHT 0x{to565(REC_LIGHT):04x}u",
                f"#define UI_QR_LIGHT 0x{to565(QR_LIGHT):04x}u", f"#define UI_QR_DARK 0x{to565(QR_DARK):04x}u",
                f"#define UI_CRASH_BG 0x{to565(CRASH_BG):04x}u", f"#define UI_CRASH_INK 0x{to565(CRASH_INK):04x}u", "",
                "/* the eleven palettes before THEME: " + " ".join(OLD11) + " */",
                "static const uint8_t UI_PALETTE_MIGRATE11[11] = {" +
                ", ".join(str(names.index(OLD11_TO_NEW.get(n, SKIPP))) for n in OLD11) + "};",
                "/* Felucca's oldest twenty: " + " ".join(OLD) + " */",
                "static const uint8_t UI_PALETTE_MIGRATE20[20] = {" +
                ", ".join(str(names.index(OLD_TO_NEW.get(n, SKIPP))) for n in OLD) + "};", ""]
        Path(a.out).write_text("\n".join(out))
    for f in fails:
        print("FAIL", f)
    if fails:
        sys.exit(1)


if __name__ == "__main__":
    main()
