// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
//
// The themes' colours, shared by the editor (editor.html) and the phone sampler (sampler/). They change with the firmware:
// PAL_BUILTIN is tools/gen_ui_palettes.py's, which web/test_web.mjs checks. Match a device's theme by name, not by place.
"use strict";

/* (Skiff #27) THEME CUSTOM: the colours a set holds (COLORS, cmd 39), each theme's own to start from (tools/gen_ui_palettes.py:
   BG SURF TEXT THEME ACCENT, then the six tracks', RGB565; test_web.mjs checks them against build/gen/ui_palettes.h), the
   tokens the editor wears while CUSTOM is in use, and the contrast it warns by (WCAG; below the generator's minimums, so
   no theme of the device's warns). After Felucca 1.6's custom palette (palette.js, Leo Kuroshita) */
const PAL_ROLES = ["BG", "SURF", "TEXT", "THEME", "ACCENT", "T1", "T2", "T3", "T4", "T5", "T6"];
const PAL_BUILTIN = [
  ["SKIPP", 0x0083, 0x0926, 0xf7de, 0xfeb0, 0xfdc9, 0xfbcb, 0x2eb7, 0xfe6a, 0x659f, 0xec7b, 0xb74d],
  ["HI-CON", 0x0000, 0x2945, 0xffdf, 0xff40, 0x073f, 0xff40, 0xff40, 0xff40, 0xff40, 0xff40, 0xff40],
  ["PAPER", 0xf77c, 0xe6d9, 0x20e3, 0x0aa8, 0xa9c1, 0x0aa8, 0x0aa8, 0x0aa8, 0x0aa8, 0x0aa8, 0x0aa8],
  ["REEF", 0x3005, 0x5806, 0xff77, 0xf612, 0xf792, 0xcbcb, 0x5e76, 0xf792, 0xf49e, 0xb66b, 0xfdfd],
  ["KELP", 0x00a1, 0x09c6, 0xf7fc, 0xbf6b, 0xfe09, 0xfe09, 0x3e8f, 0xf7fc, 0xad3f, 0xfc6d, 0xbf6b],
  ["DUSK", 0x1883, 0x3948, 0xd75e, 0x9d1c, 0xf62d, 0xb429, 0x7d9c, 0xf62d, 0x8419, 0x9dec, 0xae9d],
  ["SUNSET", 0x10a5, 0x2949, 0xffef, 0xfd46, 0xfc4d, 0xfc4d, 0xfea8, 0xe3b2, 0x8c7b, 0xfd46, 0xbc36],
  ["CALM", 0x18a4, 0x3928, 0xfffe, 0xfed4, 0xec77, 0xcbf4, 0xfed4, 0xe574, 0xac37, 0xff76, 0xc413],
].map(([name, ...c]) => ({ name, c }));
const rgb8 = (c) => [(c >> 11) * 255 / 31 | 0, ((c >> 5) & 63) * 255 / 63 | 0, (c & 31) * 255 / 31 | 0];   /* (as the generator's) */
const hex565 = (c) => "#" + rgb8(c).map((x) => x.toString(16).padStart(2, "0")).join("");
const from565hex = (s) => {
  const m = /^#?([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(String(s));
  return m ? (parseInt(m[1], 16) >> 3) << 11 | (parseInt(m[2], 16) >> 2) << 5 | parseInt(m[3], 16) >> 3 : 0;
};
/* gfx.c ux_mix: a + (b - a) * pct / 100 per channel, rounded half away from zero; ux_luma: 0..255 */
const mix565 = (a, b, pct) => [[11, 31], [5, 63], [0, 31]].reduce((o, [sh, mk]) => {
  const x = (a >> sh) & mk, d = (((b >> sh) & mk) - x) * pct;
  return o | (x + Math.trunc((d + (d >= 0 ? 50 : -50)) / 100)) << sh;
}, 0);
const luma565 = (c) => { const [r, g, b] = rgb8(c); return (r * 54 + g * 183 + b * 19) >> 8; };
const contrast565 = (a, b) => {
  const lum = (c) => rgb8(c).map((v) => (v /= 255) <= 0.04045 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4)
    .reduce((s, v, i) => s + v * [0.2126, 0.7152, 0.0722][i], 0);
  const x = lum(a), y = lum(b);
  return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05);
};
/* [role, on role, the least contrast]: words, values and curves, the one active thing, a lane (and its number on it) */
const PAL_RULE = [[2, 0, 4.5], [2, 1, 4.5], [3, 0, 3], [4, 0, 3], ...[5, 6, 7, 8, 9, 10].map((k) => [k, 0, 3])];   /* (symmetric) */
const colorWarnings = (c) => PAL_RULE.map(([a, b, min]) => ({ a: PAL_ROLES[a], b: PAL_ROLES[b], r: contrast565(c[a], c[b]), min }))
  .filter((x) => x.r < x.min);
/* the editor in THEME CUSTOM: its tokens from the set (as the device derives its own: MID and DIM from BG to TEXT, a
   raised tile SURF to TEXT); the look's faces stay data-theme's */
const customTokens = (c) => {
  const light = luma565(c[0]) > 128;
  return { "--bg": hex565(c[0]), "--tile": hex565(c[1]), "--raise": hex565(mix565(c[1], c[2], 8)),
    "--hover": hex565(mix565(c[1], c[2], 16)), "--fg": hex565(c[2]), "--dim": hex565(mix565(c[0], c[2], 62)),
    "--line": hex565(mix565(c[0], c[2], 42)), "--head": hex565(c[3]), "--on-trk": hex565(c[0]),
    "--txmix": light ? "62%" : "100%", "color-scheme": light ? "light" : "dark",
    ...Object.fromEntries([1, 2, 3, 4, 5, 6].map((k) => [`--t${k}`, hex565(c[4 + k])])) };
};
