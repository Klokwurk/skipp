// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
//
// Talking to the FM-1 (EDITOR_PROTOCOL.md), shared by the editor (editor.html) and the phone sampler (sampler/): commands,
// requests and replies, the ports it may be on, and the link that sends one request at a time. A plain script, loaded
// before samples.js and the page's own; no page elements in here, so web/test_web.mjs runs it whole.
"use strict";

/* ---------------------------------------------------------------- protocol --- */
const HDR = [0x7D, 0x46, 0x4C];
const CMD = { INFO: 1, GET: 2, SET: 3, DUMP: 4, DESC: 5, STEP_GET: 6, STEP_SET: 7, PRESET: 8, PROJECT: 9, NAMES: 10,
  SMP_BEGIN: 11, SMP_WRITE: 12, SMP_END: 13, SMP_ERASE: 14, SMP_INFO: 15,
  UP_LIST: 16, UP_GET: 17, UP_PUT: 18, UP_STORE: 19, UP_LOAD: 20, UP_ERASE: 21,
  WATCH: 22, CHANGED: 23, RELOAD: 24, PING: 25, STEP_CHANGED: 26,
  TRACK: 27, TRACK_MIX: 28, TRACK_DUMP: 29, TRACK_STEP: 30,
  TRACK_PARAM: 31, TRACK_CHANGED: 32, SONG: 33,
  UI_STATE: 34, UI_SET: 35, UI_PALETTES: 36, FAV_GET: 37, FAV_SET: 38, COLORS: 39,
  MOTION: 64, BACKUP_LIST: 65, BACKUP_GET: 66, BACKUP_PUT: 67,
  FM6_GET: 68, FM6_PUT: 69, FM6_LIST: 70, FM6_ERASE: 71, MENU_DESC: 72, MENU_SET: 73, TRANSPORT: 76, PROJ_NAME: 77, POOL: 78, LIST: 79, PERFORM: 80,
  SMP_MIX: 81, LIST2: 82, CAST: 83, PANEL: 84 };
/* frames the device sends on its own (while WATCH is on); never replies */
const PUSH = new Set([CMD.CHANGED, CMD.RELOAD, CMD.STEP_CHANGED, CMD.TRACK_CHANGED]);
/* user preset bank: name 1..12 printable ASCII, a 16-step pattern of (note, flags 1 acc 2 slide 4 tie) */
const UP = { NAME_MAX: 12, PAT: 16, LIST_MAX: 16 };
const PAT_REST = 65;                              /* (#28) LIST: an entry that is a REST (patterns 1..64, 0 empty) */
const F = { INT: 0, PCT: 1, BIPCT: 2, TIME: 3, LFOHZ: 4, CUTOFF: 5, DB: 6, SEMI: 7, ENUM: 8, BPM: 9, NOTE: 10, ONOFF: 11, OCT: 12, STEPS: 13, ST16: 14 };
const v14enc = (v) => { const u = Math.max(-8192, Math.min(8191, Math.round(v))) + 8192; return [u & 0x7F, (u >> 7) & 0x7F]; };
const v14dec = (lo, hi) => (lo | (hi << 7)) - 8192;
function strEnc(s) { const a = []; for (const c of String(s)) a.push(c.charCodeAt(0) & 0x7F); a.push(0); return a; }

/* only ever builds F0 7D 46 4C ... F7 */
function frame(cmd, args = []) {
  for (const b of args) if (!(Number.isInteger(b) && b >= 0 && b <= 0x7F)) throw new Error("bad data byte " + b);
  return [0xF0, ...HDR, cmd & 0x7F, ...args, 0xF7];
}
/* -> {cmd, a} or null when it is not an editor frame */
function unframe(d) {
  if (!d || d.length < 6 || d[0] !== 0xF0 || d[d.length - 1] !== 0xF7) return null;
  if (d[1] !== HDR[0] || d[2] !== HDR[1] || d[3] !== HDR[2]) return null;
  return { cmd: d[4], a: Array.from(d.slice(5, d.length - 1)) };
}

/* the DRUM grid (firmware v5): a step's lane hits and their accents, bit l = lane l. Each lane plays its GM note
   (eng_drum.c DRUM_LANE_NOTE) on any engine; LANE_OF: the lane a GM note 35..81 strikes (drum_lane; others fold
   to their octave of 36..47). LANES and LANE_NOTE are in samples.js */
const LANE_OF = "00612153535455757773777675555555773366336665577";
const LANE_ALIAS = { CONGA: 5, CLAVE: 6, CYM: 7, BD: 0, SD: 1, CP: 2, CH: 3, OH: 4 };
const drumLane = (n) => +LANE_OF[(n >= 35 && n <= 81 ? n : 36 + ((n + 120 - 36) % 12)) - 35];
/* the lanes a step strikes (its hits, its notes on their lanes) and which are accented (step_lanes / step_accents) */
const stepLanes = (s) => (s.time !== 0 ? 0 : s.notes.slice(0, s.n).reduce((m, n) => m | (1 << drumLane(n)), s.hit | 0));
/* (Skipp 0.9.6) a lane's second sound, on a kit from a bank of pads, is a note of its own (eng_drum.c DRUM_LANE_NOTE2) */
const LANE_NOTE2 = [24, 26, 27, 30, 34, 33, 25, 53];
const stepSecond = (s) => (s.time !== 0 ? 0 : s.notes.slice(0, s.n).reduce((m, n) => (LANE_NOTE2.includes(n) ? m | (1 << LANE_NOTE2.indexOf(n)) : m), 0));
const stepAccents = (s) => (s.flags & 1 ? stepLanes(s) : (s.acc | 0) & stepLanes(s));
/* hits as text, an accent marked ">" ("KICK >SNARE HATCL"), and back: null when a word is not a lane */
const hitsText = (hit, acc) => LANES.map((nm, l) => (hit >> l & 1 ? (acc >> l & 1 ? ">" : "") + nm : "")).filter(Boolean).join(" ");
function parseHits(text) {
  let hit = 0, acc = 0;
  for (const w of String(text).toUpperCase().split(/[\s,]+/).filter(Boolean)) {
    const a = w.startsWith(">"), nm = a ? w.slice(1) : w, l = LANES.includes(nm) ? LANES.indexOf(nm) : LANE_ALIAS[nm];
    if (l == null) return null;
    hit |= 1 << l;
    if (a) acc |= 1 << l;
  }
  return { hit, acc };
}
/* the 3 bytes after a step (v5): hit & 127, acc & 127, bit 7 of each; an older firmware's step has none (0) */
const hitsEnc = (hit, acc) => [hit & 0x7F, acc & 0x7F, (hit >> 7 & 1) | (acc >> 7 & 1) << 1];
/* (Skiff W3) the mock device's MENU settings, as Skiff's firmware has them (menu_items.c; test_web.mjs checks them against
   tests/editor_test.c's menu.json): id, name, value names (THEME: the palettes), default, the device's tab */
const MENU_TABS = ["DISPLAY", "CONTROL", "AUDIO", "SYSTEM"];
const MENU = [
  { id: 0, name: "THEME", names: null, def: 0, tab: 0 }, { id: 2, name: "LARGE", names: ["OFF", "ON"], def: 0, tab: 0 },
  { id: 3, name: "ANIM", names: ["ON", "OFF"], def: 0, tab: 0 }, { id: 4, name: "LEDS", names: ["OFF", "DIM LO", "DIM HI", "INV"], def: 2, tab: 0 },
  { id: 5, name: "HOLD", names: ["0.3 s", "0.4 s", "0.5 s", "0.6 s"], def: 1, tab: 1 }, { id: 6, name: "KNOB ACCEL", names: ["OFF", "ON"], def: 0, tab: 1 },
  { id: 8, name: "BPM LOCK", names: ["OFF", "ON"], def: 0, tab: 1 }, { id: 9, name: "SPEAKER EQ", names: ["FLAT", "LOWCUT", "BASS+"], def: 0, tab: 2 },
  { id: 10, name: "USB LEVEL", names: ["MASTER", "FIXED"], def: 0, tab: 2 }, { id: 11, name: "USB SERIAL", names: ["ON", "OFF"], def: 0, tab: 3 },
  { id: 12, name: "CLICK", names: ["OFF", "REC", "ON"], def: 0, tab: 2 }, { id: 13, name: "CLICK LEVEL", names: ["LOW", "MID", "HIGH"], def: 1, tab: 2 },
  { id: 14, name: "COUNT-IN", names: ["OFF", "1 BAR", "2 BARS"], def: 0, tab: 2 }, { id: 15, name: "RESTORE LAST", names: ["ON", "OFF"], def: 0, tab: 3 },
  { id: 16, name: "SCALE LEDS", names: ["OFF", "ON"], def: 0, tab: 1 },
  { id: 17, name: "SCREEN OFF", names: ["NEVER", "5 MIN", "15 MIN", "30 MIN", "60 MIN"], def: 3, tab: 0 },
  { id: 20, name: "RETURN", names: ["SNAP", "1 BEAT", "1 BAR"], def: 2, tab: 1 },   /* ((2.0) how MOMENTARY, FX's macros, throws come back) */
  { id: 21, name: "KEEP SENDS", names: ["OFF", "ON"], def: 0, tab: 1 }];   /* ((2.5) ON: a sound load keeps CHORUS DELAY REVERB) */
/* (Skiff W1) a step's trig condition (core.h TC_NAME; INFO 43 01 says how many) */
const TC_NAMES = ["--", "FILL", "!FILL", "1:2", "2:2", "1:3", "2:3", "3:3", "1:4", "2:4", "3:4", "4:4"];
const LANE_LABEL = ["KICK", "SNARE", "CLAP", "CL HAT", "OP HAT", "TOM", "RIM", "BELL"];   /* (the lanes as the unit names them) */
function readHits(r, o) {
  o.hit = 0; o.acc = 0;
  if (r.i + 3 <= r.a.length) { const h = r.b(), c = r.b(), x = r.b(); o.hit = h | (x & 1) << 7; o.acc = (c | (x & 2) << 6) & o.hit; }
  o.chance = r.i < r.a.length ? r.b() : 100;
  if (o.chance > 100) throw new Error("Invalid step chance");
  o.ratchet = r.i < r.a.length ? r.b() : 1;       /* RATCH (INFO 52 01): the step's hits 1..4; older firmware: 1 */
  if (o.ratchet < 1 || o.ratchet > 4) throw new Error("Invalid step ratchet");
  o.flam = r.i < r.a.length ? r.b() : 0;          /* (Skiff W1, INFO 43 01) FLAM, COND, NUDGE + 32; older firmware: none */
  o.cond = r.i < r.a.length ? r.b() : 0;
  o.nudge = (r.i < r.a.length ? r.b() : 32) - 32;
  o.ties = r.i < r.a.length ? r.b() : 0;          /* ((2.0, #25, INFO 57 01 bit 6) bit k: note k goes on from the step before */
  if (o.flam > 1 || o.cond >= TC_NAMES.length || o.nudge > 31 || o.ties > 15) throw new Error("Invalid step extras");
  return o;
}

class Reader {
  constructor(a) { this.a = a; this.i = 0; }
  b() { if (this.i >= this.a.length) throw new Error("short reply"); return this.a[this.i++]; }
  v() { const lo = this.b(); return v14dec(lo, this.b()); }
  s() { let s = ""; for (;;) { const c = this.b(); if (!c) return s; s += String.fromCharCode(c); } }
}

const parse = {
  [CMD.INFO](a) {
    const r = new Reader(a);
    const o = { version: r.s(), nengines: r.b(), pcount: r.b(), gcount: r.b(), nstep: r.b(), pe0: r.b(), engines: [] };
    for (let i = 0; i < o.nengines; i++) o.engines.push(r.s());
    o.chainRows = 0;
    o.ntrk = r.i < a.length ? r.b() : 0;             /* v3: tracks (0 = older firmware, one instrument) */
    o.uiCaps = 0;
    const trailer = a.slice(r.i);
    if (trailer[0] === 16) o.chainRows = 16;       /* existing v6 SONG capability */
    if (trailer.length >= 4 && trailer[0] === 16 && trailer[1] === 0x55 && trailer[2] === 1)
      o.uiCaps = trailer[3] & 31;                 /* tagged preferences; never interpret old PR bytes as SONG ((Skiff #27)
                                                     bit 4: COLORS) */
    o.motionMax = 0; o.chance = false; o.backupCaps = 0;
    if (o.uiCaps && trailer[4] === 0x4d && trailer[5] === 1 && trailer[6] === 64) {
      o.motionMax = 64; o.chance = trailer[7] === 1;
      if (trailer[8] === 0x42 && trailer[9] === 1) o.backupCaps = trailer[10] & 3;
    }
    o.fm6 = null;                                 /* FM6 patches (cmds 68..71): the factory and bank slot counts */
    o.syncCaps = 0;                               /* live sync: bit 0 WATCH while on keeps pending pushes, bit 1 no RELOAD */
    o.ratchet = 0;                                /* a step's ratchet (STEP_SET's byte after the chance), 0 = none */
    o.stepx = 0;                                  /* (Skiff W1) a step's FLAM, COND, NUDGE after it: the COND count, 0 = none */
    o.locks = false;                              /* (1.1, INFO 4C 01) MOTION ops 5..7: locks, their kinds */
    o.menuCount = 0;                              /* (1.0.4, INFO 4E 01 count) the MENU settings MENU_DESC offers */
    o.skiff = 0;                                  /* (Skiff W3, INFO 57 01 caps) bits: 0 TRANSPORT, 1 PROJ_NAME, 2 POOL, 3 LIST,
                                                     4 PERFORM, (#21) 5 SMP_MIX, (2.0, #25) 6 a step's ties */
    o.song2 = 0;                                  /* (2.0, INFO 58 01 caps) bit 0: LIST2, NEW, COPY+, CHAIN, ONCE, the pool's
                                                     EMPTY and CLEAR UNUSED */
    o.cast = 0;                                   /* (Skiff Studio, INFO 59 01 caps) bit 0: the cast (cmd 83), the Screen tab;
                                                     (2.7) bit 1: PANEL (cmd 84, an FM-1's); bit 2: an SMK-37's cast (its
                                                     copy: felucca_cast_smk.wasm) */
    for (const p of [8, 11]) if (o.motionMax && trailer[p] === 0x46 && trailer[p + 1] === 1) {   /* for the editor's */
      o.fm6 = { factory: trailer[p + 2], bank: trailer[p + 3], caps: 0 };                         /* PRESET / G_ENGSEL */
      if (trailer[p + 4] === 0x53 && trailer[p + 5] === 1) o.syncCaps = trailer[p + 6] & 3;
      /* FM6 v2 (1.0.3): bit 0 no bank (SLOT F1..F8, 8 = OWN), bit 1 the user presets carry their patch (target 3) */
      if (trailer[p + 7] === 0x50 && trailer[p + 8] === 1) o.fm6.caps = trailer[p + 9] & 3;
      let r = trailer[p + 7] === 0x50 ? p + 10 : p + 7;                                   /* RATCH after FM6 v2 */
      if (trailer[r] === 0x4E && trailer[r + 1] === 1) { o.menuCount = trailer[r + 2]; r += 3; }   /* and the MENU settings (1.0.4) */
      if (o.syncCaps && trailer[r] === 0x52 && trailer[r + 1] === 1) o.ratchet = trailer[r + 2];   /* RATCH: max hits */
      if (trailer[r] === 0x52 && trailer[r + 1] === 1) r += 3;
      if (trailer[r] === 0x4C && trailer[r + 1] === 1) { o.locks = true; r += 3; }        /* parameter locks (1.1) */
      if (trailer[r] === 0x54 && trailer[r + 1] === 1) {                                  /* (Skiff phase 6) the light */
        o.light = { tracks: trailer[r + 2], engines: trailer[r + 3] | trailer[r + 4] << 7 | trailer[r + 5] << 14 };   /* tracks */
        r += 6;
      }
      if (trailer[r] === 0x43 && trailer[r + 1] === 1) { o.stepx = trailer[r + 2]; r += 3; }   /* (Skiff W1) FLAM COND NUDGE */
      if (trailer[r] === 0x4B && trailer[r + 1] === 1) r += 3;   /* (the DRUM-X kit of Skiff and of Skipp to 5: not edited here) */
      if (trailer[r] === 0x57 && trailer[r + 1] === 1) { o.skiff = trailer[r + 2] & 127; r += 3; }   /* (Skiff W3) TRANSPORT .. (2.0) ties */
      if (trailer[r] === 0x49 && trailer[r + 1] === 1) {                                  /* (Skiff 1.3) wide ids: */
        o.pcount = trailer[r + 2] | trailer[r + 3] << 7;                                 /* P_COUNT and P_E0 whole */
        o.pe0 = trailer[r + 4] | trailer[r + 5] << 7;
        r += 6;
      }
      if (trailer[r] === 0x58 && trailer[r + 1] === 1) { o.song2 = trailer[r + 2] & 127; r += 3; }   /* (2.0) the song's */
      if (trailer[r] === 0x59 && trailer[r + 1] === 1) o.cast = trailer[r + 2] & 127;   /* (Skiff Studio) the cast, last */
    }
    o.light = o.light || { tracks: 0, engines: 0 };   /* the tracks that may not play some engines, and those engines */
    return o;
  },
  [CMD.UI_STATE](a) {
    const r = new Reader(a), o = { caps: r.b(), palette: r.b(), font: r.b(), monitor: r.b(), filter: r.b() };
    const u28 = () => r.b() | r.b() << 7 | r.b() << 14 | r.b() << 21;
    o.favoriteSig = u28(); o.bankSig = u28(); return o;
  },
  [CMD.UI_SET](a) { const r = new Reader(a); return { rc: r.b(), id: r.b(), value: r.b(), ...parse[CMD.UI_STATE](a.slice(3)) }; },
  [CMD.UI_PALETTES](a) { const r = new Reader(a), n = r.b(); return Array.from({ length: n }, () => r.s()); },
  /* (Skiff #27) COLORS: rc, flags (bit 0 a set stored, bit 1 in use), its look, then pack7 of the set's 22 bytes: PAL_ROLES
     as RGB565, low byte first */
  [CMD.COLORS](a) {
    const raw = unpack7(a.slice(3));
    return { rc: a[0], stored: !!(a[1] & 1), active: !!(a[1] & 2), look: a[2],
      c: Array.from({ length: raw.length >> 1 }, (_, i) => raw[2 * i] | raw[2 * i + 1] << 8) };
  },
  [CMD.FAV_GET](a) {
    const r = new Reader(a), rc = r.b(); if (rc) return { rc };
    const o = { rc, engine: r.b(), start: r.v(), count: r.b() };
    o.values = Array.from({ length: o.count }, () => !!r.b()); return o;
  },
  [CMD.FAV_SET](a) {
    const r = new Reader(a), rc = r.b();
    return rc === 0 || rc === 3 || rc === 4 ? { rc, engine: r.b(), preset: r.v(), on: !!r.b() } : { rc };
  },
  [CMD.GET](a) { const r = new Reader(a); return { ...widIn(r.b(), r.b()), value: r.v() }; },
  [CMD.SET](a) { return parse[CMD.GET](a); },
  /* needs the counts from INFO */
  [CMD.DUMP](a, info) {
    const r = new Reader(a);
    const o = { engine: r.b(), preset: r.b(), p: [], g: [] };
    for (let i = 0; i < info.pcount; i++) o.p.push(r.v());
    for (let i = 0; i < info.gcount; i++) o.g.push(r.v());
    return o;
  },
  [CMD.DESC](a) {
    const r = new Reader(a);
    const o = { ...widIn(r.b(), r.b()), fmt: r.b(), min: r.v(), max: r.v(), def: r.v(), label: r.s(), unit: r.s(), names: [] };
    if (o.fmt === F.ENUM) for (let i = 0; i <= o.max - o.min && i < 24; i++) o.names.push(r.s());
    return o;
  },
  [CMD.STEP_GET](a) {
    const r = new Reader(a);
    const o = { index: r.b(), n: r.b(), notes: [r.b(), r.b(), r.b(), r.b()], time: r.b(), flags: r.b(), vel: r.b() };
    return readHits(r, o);
  },
  [CMD.STEP_SET](a) { return parse[CMD.STEP_GET](a); },
  [CMD.PRESET](a) { const r = new Reader(a); return { engine: r.b(), preset: r.b() }; },
  /* (Skiff W3) MENU_DESC: index, id (127: past the list), kind (0 names, 1 a number), value, min, max, name, the names (0)
     or a unit (1); (1.0.5) the device's tab and its name (older: tab -1) */
  [CMD.MENU_DESC](a) {
    const r = new Reader(a), o = { index: r.b(), id: r.b() };
    if (o.id === 127) return o;
    Object.assign(o, { kind: r.b(), value: r.v(), min: r.v(), max: r.v(), name: r.s(), names: null, unit: "", tab: -1, tabName: "" });
    if (o.kind === 0) { o.names = []; for (let i = 0; i <= o.max - o.min; i++) o.names.push(r.s()); }
    else o.unit = r.s();
    if (r.i < a.length) { o.tab = r.b(); o.tabName = r.s(); }
    return o;
  },
  [CMD.MENU_SET](a) { const r = new Reader(a); return { rc: r.b(), id: r.b(), value: r.v() }; },
  /* (Skiff W3) TRANSPORT: rc, playing, counting in, the request the audio has yet to take (1 start, 2 stop, 3 restart),
     the armed tracks (a bit each), the selected track; (2.8, #186) saved: 0 yes, 1 not yet, 2 RESTORE LAST OFF
     (-1: firmware before it) */
  [CMD.TRANSPORT](a) {
    const r = new Reader(a);
    return { rc: r.b(), playing: !!r.b(), counting: !!r.b(), pending: r.b(), rec: r.b(), sel: r.b(),
      saved: r.i < a.length ? r.b() : -1 };
  },
  /* (Skiff W3) PROJ_NAME: op, rc (0 done, 1 refused, 2 failed), the music's slot (-1: none), changed since, its name,
     each slot: used, its name */
  [CMD.PROJ_NAME](a) {
    const r = new Reader(a), o = { op: r.b(), rc: r.b(), cur: r.b(), changed: !!r.b(), name: r.s() };
    if (o.cur === 127) o.cur = -1;
    o.slots = [0, 1, 2, 3].map(() => ({ used: !!r.b(), name: r.s() }));
    return o;
  },
  /* (Skiff W3) POOL: op, rc (0 cleared, 1 nothing to clear, 2 in use, 3 playing, 4 failed), each pattern: LEN (0 empty),
     what uses it */
  [CMD.POOL](a) {
    const r = new Reader(a), o = { op: r.b(), rc: r.b(), pats: [] };
    for (let i = 0; i < 64; i++) o.pats.push({ len: r.b(), refs: r.b() });
    return o;
  },
  /* (Skiff W3) LIST: op, rc (0 done, 1 empty, 2 without its automation, 3 playing, 4 PATTERNS FULL, 5 failed), SONG, each
     track: the entry it is on, the one staged (-1: none), its pattern (0..63, -1 none), its 16 entries (pattern 1..64,
     (#28) PAT_REST a REST, 0 empty; REPS 1..16). (2.0) LIST2 the same, SONG 0..2 (2 ONCE) and a REPS byte 16 an entry on
     CHAIN (chain: its REPS 1); ((#30) snd: INFO 58 01 bit 1, each entry's sound after it, [0 none; 1..63 an engine + 1,
     its preset; 64 + a user slot, 0]) */
  [CMD.LIST](a, two = false, snd = false) {
    const r = new Reader(a), o = { op: r.b(), rc: r.b(), song: two ? r.b() : +!!r.b(), tracks: [] }, n = (v) => (v === 127 ? -1 : v);
    while (r.i < a.length) {
      const x = { cur: n(r.b()), next: n(r.b()), pat: n(r.b()), ent: [] };
      for (let e = 0; e < 16; e++) {
        const p = r.b(), v = r.b(), chain = two && v === 16;
        x.ent.push({ pat: p, reps: chain ? 1 : (v & 15) + 1, chain, snd: snd ? [r.b(), r.b()] : [0, 0] });
      }
      o.tracks.push(x);
    }
    return o;
  },
  [CMD.LIST2](a, snd = false) { return parse[CMD.LIST](a, true, snd); },
  /* (Skiff W3) PERFORM: op, rc, LAUNCH (0 LOOP .. 3 NOW), the scene last recalled or stored (-1 none), the scenes kept
     (a bit each), each track: muted, its mute staged (0 none, 1 to unmute, 2 to mute) */
  [CMD.PERFORM](a) {
    const r = new Reader(a), o = { op: r.b(), rc: r.b(), launch: r.b(), last: r.b(), scenes: 0, tracks: [] };
    if (o.last === 127) o.last = -1;
    o.scenes = r.b() | r.b() << 7 | r.b() << 14;
    while (r.i < a.length) o.tracks.push({ muted: !!r.b(), staged: r.b() });
    return o;
  },
  [CMD.PROJECT](a) { const r = new Reader(a); return { op: r.b(), slot: r.b(), used: r.b() }; },
  [CMD.SONG](a) {
    const r = new Reader(a);
    const o = { op: r.b(), rc: r.b(), count: r.b(), playing: r.b(), row: r.b(), remaining: r.b(), rows: [] };
    for (let i = 0; i < o.count; i++) o.rows.push({ slot: r.b(), repeat: r.b() });
    return o;
  },
  [CMD.MOTION](a) {
    const r = new Reader(a), o = { track: r.b(), rc: r.b(), on: !!r.b(), count: r.b(), max: r.b(), events: [] };
    const kinds = o.count > 0 && a.length === 5 + o.count * 5;   /* (1.1: after ops 5..7, a kind per record: 0 automation, 1 lock;
                                                                 * none to say with none) */
    if (o.count > o.max || o.max !== 64 || (a.length !== 5 + o.count * 4 && !kinds)) throw new Error("Invalid motion reply");
    for (let i = 0; i < o.count; i++) { const s = r.b(); o.events.push({ step: s & 63, param: r.b() | (s >> 6 & 1) << 7, value: r.v() }); }   /* ((1.3) bit 6:
                                                                 the id's bit 7) */
    o.kinds = kinds;
    if (kinds) o.events.forEach((e) => { e.lock = r.b() === 1; });
    return o;
  },
  [CMD.NAMES](a) {
    const r = new Reader(a);
    const o = { engine: r.b(), names: [] };
    const n = r.b();
    for (let i = 0; i < n; i++) o.names.push(r.s());
    o.titles = [];
    try { o.titles.push(r.s(), r.s()); } catch (e) { o.titles = []; }   /* older firmware: no page titles */
    return o;
  },
  [CMD.SMP_BEGIN](a) { const r = new Reader(a); return { slot: r.b(), rc: r.b() }; },
  [CMD.SMP_WRITE](a) { const r = new Reader(a); return { slot: r.b(), offset: r.b() | (r.b() << 7) | (r.b() << 14), rc: r.b() }; },
  [CMD.SMP_END](a) { return parse[CMD.SMP_BEGIN](a); },
  [CMD.SMP_ERASE](a) { return parse[CMD.SMP_BEGIN](a); },
  [CMD.SMP_INFO](a) {
    const r = new Reader(a);
    const o = { nslots: r.b(), slotKiB: r.b(), slots: [] };
    for (let i = 0; i < o.nslots; i++) o.slots.push({ zones: r.b(), name: r.s(), kib: r.b() });
    return o;
  },
  /* (#21) slot, rc (0, 1 nothing set: an empty slot, 2 set but not kept: the sample fills the slot), each sound's keys,
     then LEVEL x 16, REV x 16, DLY x 16 (0..127) -> {slot, rc, keys: [[lo, hi]], mix: [[LEVEL, REV, DLY]] per sound} */
  [CMD.SMP_MIX](a) {
    const r = new Reader(a), o = { slot: r.b(), rc: r.b(), keys: [], mix: [] }, n = r.b();
    for (let i = 0; i < n; i++) o.keys.push([r.b(), r.b()]);
    const v = Array.from({ length: 48 }, () => r.b());
    for (let i = 0; i < n; i++) o.mix.push([v[i], v[16 + i], v[32 + i]]);
    return o;
  },
  [CMD.UP_LIST](a) {
    const r = new Reader(a);
    const o = { start: r.b(), count: r.b(), total: r.b(), slots: [] };
    for (let i = 0; i < o.count; i++) o.slots.push({ slot: o.start + i, used: r.b(), engine: r.b(), name: r.s() });
    return o;
  },
  /* needs P_COUNT from INFO */
  [CMD.UP_GET](a, info) {
    const r = new Reader(a);
    const o = { slot: r.b(), used: r.b(), engine: r.b(), name: r.s(), p: [], pattern: [] };
    for (let i = 0; i < info.pcount; i++) o.p.push(r.v());
    for (let i = 0; i < UP.PAT; i++) o.pattern.push([r.b(), r.b()]);
    o.grid = null;                                   /* v5: kind 1 = a drum grid (the pairs its low 7 bits), 16 x hi */
    if (r.i < a.length && r.b() === 1 && r.i + UP.PAT <= a.length) {
      o.grid = o.pattern.map(([h, c]) => { const x = r.b(), hit = h | (x & 1) << 7; return [hit, (c | (x & 2) << 6) & hit]; });
      o.pattern = null;
    }
    return o;
  },
  [CMD.UP_PUT](a) { return parse[CMD.SMP_BEGIN](a); },
  [CMD.UP_STORE](a) { return parse[CMD.SMP_BEGIN](a); },
  [CMD.UP_LOAD](a) { return parse[CMD.SMP_BEGIN](a); },
  [CMD.UP_ERASE](a) { return parse[CMD.SMP_BEGIN](a); },
  [CMD.WATCH](a) { return { on: new Reader(a).b() }; },
  [CMD.CHANGED](a) { return parse[CMD.GET](a); },
  [CMD.RELOAD](a) { const r = new Reader(a); return { engine: r.b(), preset: r.b(), track: r.i < a.length ? r.b() : 0 }; },
  [CMD.PING](a) { return {}; },
  [CMD.STEP_CHANGED](a) { const r = new Reader(a); return { index: r.b(), track: r.i < a.length ? r.b() : 0 }; },
  /* v3: tracks (1.0: four synth parts; earlier firmware: track 4 the drum part, engine byte NENGINES) */
  [CMD.TRACK](a) {
    const r = new Reader(a);
    const o = { sel: r.b(), ntrk: r.b(), tracks: [] };
    for (let i = 0; i < o.ntrk; i++) o.tracks.push({ engine: r.b(), preset: r.b(), level: r.v(), mute: r.b(), armed: r.b() });
    return o;
  },
  [CMD.TRACK_MIX](a) { const r = new Reader(a); return { track: r.b(), level: r.v(), mute: r.b() }; },
  [CMD.TRACK_DUMP](a, info) {
    const r = new Reader(a);
    const o = { track: r.b(), engine: r.b(), preset: r.b(), p: [] };
    for (let i = 0; i < info.pcount; i++) o.p.push(r.v());
    return o;
  },
  [CMD.TRACK_STEP](a) {
    const r = new Reader(a);
    return readHits(r, { track: r.b(), index: r.b(), n: r.b(), notes: [r.b(), r.b(), r.b(), r.b()], time: r.b(), flags: r.b(), vel: r.b() });
  },
  /* v4: a parameter of any track (the selection stays), and its push for a track that is not selected */
  [CMD.TRACK_PARAM](a) { const r = new Reader(a), t = r.b(); return { track: t & 63, id: r.b() | (t >> 6 & 1) << 7, value: r.v() }; },   /* ((1.3)
                                                    bit 6 of the track byte: the id's bit 7) */
  [CMD.TRACK_CHANGED](a) { return parse[CMD.TRACK_PARAM](a); },
  /* FM6 patches: target 0 a track, 1 the bank (retired in 1.0.3: rc 3), 2 a factory patch, 3 a user preset's patch
     (INFO fm6.caps bit 1); packed: the 128-byte record */
  [CMD.FM6_GET](a) { return { target: a[0], index: a[1], rc: a[2], packed: a[2] ? null : a.slice(3, 3 + 128) }; },
  [CMD.FM6_PUT](a) { return { target: a[0], index: a[1], rc: a[2] }; },
  [CMD.FM6_LIST](a) {
    const r = new Reader(a), o = { factory: r.b(), bank: r.b(), slots: [] };
    for (let i = 0; i < o.factory + o.bank; i++) { const used = r.b(); o.slots.push({ used: !!used, name: r.s() }); }
    return o;
  },
  [CMD.FM6_ERASE](a) { return { index: a[0], rc: a[1] }; },
};
/* ((2.0, #30) a Song tab reply (request r) as device d sends it: LIST2's with each entry's sound when INFO 58 01 has bit 1) */
const songReply = (d, r, a) => (r[0] === CMD.LIST2 ? parse[CMD.LIST2](a, !!(d.info.song2 & 2)) : parse[r[0]](a));

/* a name the device accepts: printable ASCII, 1..12 characters */
/* (Skiff W3) a project's name as the device keeps it: upper case, printable ASCII, 12 at most ("" = none) */
function cleanProjName(s) { return String(s ?? "").toUpperCase().replace(/[^\x20-\x7E]/g, "").trim().slice(0, 12); }
function upName(s) { return String(s ?? "").replace(/[^\x20-\x7E]/g, "").trim().slice(0, UP.NAME_MAX) || "PATCH"; }

/* (Skiff 1.3, EDITOR_PROTOCOL.md "Wide ids") a track parameter from 128 on goes out as scope 2, id - 128, and comes back
   so: the editor keeps scope 0 and the whole id */
const widOut = (scope, id) => (scope === 0 && id >= 128 ? [2, id - 128] : [scope, id]);
const widIn = (scope, id) => (scope === 2 ? { scope: 0, id: id + 128 } : { scope, id });
const req = {
  uiState: () => [CMD.UI_STATE, []],
  uiSet: (id, value) => [CMD.UI_SET, [id, value]],
  uiPalettes: () => [CMD.UI_PALETTES, []],
  /* (Skiff #27) none: the state; 0 show, 1 store (a look, 11 RGB565); 2 remove, 3 drop what is shown */
  colors: (o, look, c) => [CMD.COLORS, o === undefined ? [] : o > 1 ? [o] : [o, look, ...pack7(c.flatMap((x) => [x & 255, x >> 8]))]],
  favGet: (engine, start, count) => [CMD.FAV_GET, [engine, ...v14enc(start), count]],
  favSet: (engine, preset, on) => [CMD.FAV_SET, [engine, ...v14enc(preset), on ? 1 : 0]],
  info: () => [CMD.INFO, []],
  get: (scope, id) => [CMD.GET, widOut(scope, id)],
  set: (scope, id, v) => [CMD.SET, [...widOut(scope, id), ...v14enc(v)]],
  dump: () => [CMD.DUMP, []],
  desc: (scope, id) => [CMD.DESC, widOut(scope, id)],
  stepGet: (i) => [CMD.STEP_GET, [i]],
  stepSet: (i, st) => {
    const n = Math.max(0, Math.min(4, st.n | 0));
    const notes = [0, 1, 2, 3].map((k) => (st.notes[k] | 0) & 0x7F);
    return [CMD.STEP_SET, [i, n, ...notes, Math.max(0, Math.min(2, st.time | 0)), st.flags & 3, (st.vel | 0) & 0x7F,
      ...(st.hit == null && st.chance == null ? [] : hitsEnc(st.hit | 0, st.acc | 0)),
      ...(st.chance == null ? [] : [Math.max(0, Math.min(100, st.chance | 0))]),
      ...(st.chance == null || st.ratchet == null ? [] : [Math.max(1, Math.min(4, st.ratchet | 0))]),   /* (only after the chance) */
      ...(st.chance == null || st.ratchet == null || st.cond == null ? [] :                           /* (Skiff W1) FLAM, COND, */
        [st.flam ? 1 : 0, Math.max(0, Math.min(TC_NAMES.length - 1, st.cond | 0)), Math.max(0, Math.min(63, (st.nudge | 0) + 32))]),   /* NUDGE, */
      ...(st.chance == null || st.ratchet == null || st.cond == null || st.ties == null ? [] : [st.ties & 15])]];   /* ((2.0) the ties) */
  },
  preset: (e, p) => [CMD.PRESET, [e & 0x7F, p & 0x7F]],
  project: (op, slot) => { if (![0, 1, 2].includes(op)) throw new Error("bad PROJECT op"); return [CMD.PROJECT, [op, slot & 3]]; },   /* 0 load, 1 save, 2 query */
  song: (op = 0, rows = []) => {
    if (![0, 1, 2, 3].includes(op) || rows.length > 16 || rows.some((r) => !Number.isInteger(r.slot) || r.slot < 0 || r.slot > 3 || !Number.isInteger(r.repeat) || r.repeat < 1 || r.repeat > 16)) throw new Error("bad SONG rows");
    return [CMD.SONG, op === 1 ? [op, rows.length, ...rows.flatMap((r) => [r.slot, r.repeat])] : [op]];
  },
  motion: (track, op = 0, arg = {}, ntrk = 1) => {   /* ntrk: INFO's (the device's tracks) */
    if (!Number.isInteger(track) || track < 0 || track >= ntrk || ![0, 1, 2, 3, 4, 5, 6, 7].includes(op)) throw new Error("Invalid motion request");
    return [CMD.MOTION, [track, ...(op === 0 ? [] : op === 1 ? [op, arg.on ? 1 : 0] : op === 2 || op === 7 ? [op] :
      op === 6 ? [op, arg.step === 127 ? 127 : arg.step & 63] :   /* (1.1: 5 a lock, 6 a step's locks, 7 the query with the kinds) */
      [op, (arg.step & 63) | (arg.param >> 7 & 1) << 6, arg.param & 127, ...(op === 3 || op === 5 ? v14enc(arg.value) : [])])]];
  },
  names: (e) => [CMD.NAMES, [e & 0x7F]],
  smpBegin: (s) => [CMD.SMP_BEGIN, [s & 0x7F]],
  smpWrite: (s, off, bytes) => [CMD.SMP_WRITE, [s & 0x7F, off & 0x7F, (off >> 7) & 0x7F, (off >> 14) & 0x7F, ...pack7(bytes)]],
  smpEnd: (s, hdr) => [CMD.SMP_END, [s & 0x7F, ...pack7(hdr)]],
  smpErase: (s) => [CMD.SMP_ERASE, [s & 0x7F]],
  smpInfo: () => [CMD.SMP_INFO, []],
  /* (#21) the slot's sounds' mix; mix: [[LEVEL, REV, DLY] (0..127)] per sound sets it (the sounds past it: as uploaded) */
  smpMix: (s, mix) => [CMD.SMP_MIX, mix ? [s & 0x7F, ...[0, 1, 2].flatMap((w) => Array.from({ length: 16 },
    (_, i) => (i < mix.length ? mix[i][w] : [127, 0, 0][w]) & 0x7F))] : [s & 0x7F]],
  upList: (start, count) => [CMD.UP_LIST, [start & 0x7F, Math.max(1, Math.min(UP.LIST_MAX, count | 0))]],
  upGet: (s) => [CMD.UP_GET, [s & 0x7F]],
  /* patch: {engine, name, p: P_COUNT values, pattern: 16 x [note, flags] or grid: 16 x [hit, acc] (v5: kind 1)} */
  upPut: (s, pt) => [CMD.UP_PUT, [s & 0x7F, pt.engine & 0x7F, ...strEnc(upName(pt.name)), ...pt.p.flatMap((v) => v14enc(v ?? 0)),
    ...(pt.grid
      ? [...Array.from({ length: UP.PAT }, (_, i) => hitsEnc(...(pt.grid[i] || [0, 0])).slice(0, 2)).flat(), 1,
         ...Array.from({ length: UP.PAT }, (_, i) => hitsEnc(...(pt.grid[i] || [0, 0]))[2])]
      : Array.from({ length: UP.PAT }, (_, i) => { const x = (pt.pattern || [])[i] || [0, 0]; return [x[0] & 0x7F, x[1] & 7]; }).flat())]],
  upStore: (s, name) => [CMD.UP_STORE, [s & 0x7F, ...strEnc(name ? upName(name) : "")]],   /* "": the device names it ("ANALOG 07") */
  upLoad: (s) => [CMD.UP_LOAD, [s & 0x7F]],
  upErase: (s) => [CMD.UP_ERASE, [s & 0x7F]],
  /* on: 1 = pushes; 3 = also TRACK_CHANGED (v4 firmware answers 3, older firmware 1) */
  watch: (on) => [CMD.WATCH, [on === 3 ? 3 : on ? 1 : 0]],
  ping: () => [CMD.PING, []],
  /* v3: tracks 0..3 */
  track: (sel) => [CMD.TRACK, sel == null ? [] : [sel & 0x7F]],
  trackMix: (tr, level, mute) => [CMD.TRACK_MIX, level == null ? [tr & 0x7F] : [tr & 0x7F, ...v14enc(level), mute ? 1 : 0]],
  trackDump: (tr) => [CMD.TRACK_DUMP, [tr & 0x7F]],
  trackStep: (tr, i, st) => [CMD.TRACK_STEP, st ? [tr & 0x7F, ...req.stepSet(i, st)[1]] : [tr & 0x7F, i & 0x7F]],
  /* v4: get (v == null) or set parameter id (P_*) of track tr, clamped as SET */
  trackParam: (tr, id, v) => [CMD.TRACK_PARAM, [(tr & 63) | (id >> 7 & 1) << 6, id & 0x7F, ...(v == null ? [] : v14enc(v))]],
  /* FM6 patches (firmware with info.fm6) */
  fm6Get: (target, i) => [CMD.FM6_GET, [target & 0x7F, i & 0x7F]],
  fm6Put: (target, i, packed) => [CMD.FM6_PUT, [target & 0x7F, i & 0x7F, ...packed.map((x) => x & 0x7F)]],
  fm6List: () => [CMD.FM6_LIST, []],
  fm6Erase: (i) => [CMD.FM6_ERASE, [i & 0x7F]],
  menuDesc: (i) => [CMD.MENU_DESC, [i & 0x7F]],
  menuSet: (id, v) => [CMD.MENU_SET, [id & 0x7F, ...v14enc(v)]],
  transport: (op = 0) => [CMD.TRANSPORT, op ? [op] : []],            /* 1 PLAY, 2 STOP, 3 RESTART, 4 REC; none: the state */
  /* id: CLEAR it ((2.0, INFO 58 01) op 2: EMPTY it; 3, no id: CLEAR UNUSED); none: the pool */
  pool: (id, op = 1) => [CMD.POOL, op === 3 ? [3] : id == null ? [] : [op === 2 ? 2 : 1, id & 63]],
  /* 1 SET (v: pattern 1..64), 2 COPY, 3 PLAY, 4 CLEAR, 5 REPS (v: 1..16; (2.0) 0 CHAIN) entry e of track k, ((2.0) 7 NEW, 8
     COPY+; (#30, LIST2's, INFO 58 01 bit 1) 9 SOUND, v: its two bytes); 6 SONG (k: 0 off, 1 on, (2.0) 2 ONCE); none: the
     lists. two: (2.0, INFO 58 01) as LIST2 (82) */
  list: (op = 0, k = 0, e = 0, v = null, two = false) => [two ? CMD.LIST2 : CMD.LIST,
    !op ? [] : op === 6 ? [6, Math.max(0, Math.min(2, +k | 0))] : v == null ? [op, k, e] : [op, k, e, ...[v].flat().map((x) => x & 0x7F)]],
  perform: (op = 0, v = 0) => [CMD.PERFORM, !op ? [] : op === 4 ? [4] : [op, v]],   /* 1 STORE, 2 RECALL, 3 MUTE, 4 CANCEL, 5 LAUNCH */
  projName: (op = 0, slot = 0, name = "") => [CMD.PROJ_NAME, op ? [op, slot & 3, ...strEnc(cleanProjName(name))] : []],   /* 1 SAVE AS, 2 RENAME */
};
/* (Skiff W3) the device's MENU settings, each as MENU_DESC describes it (none asked of firmware without them) */
async function readDeviceMenu(rq, info) {
  const items = [];
  for (let i = 0; i < (info.menuCount | 0); i++) {
    const d = parse[CMD.MENU_DESC](await rq(req.menuDesc(i)));
    if (d.id === 127) break;
    items.push(d);
  }
  return items;
}

/* which reply belongs to which request (the device echoes these) */
function replyMatches(cmd, args, a) {
  switch (cmd) {
    case CMD.MOTION: return a[0] === args[0];
    case CMD.MENU_DESC: return a[0] === args[0];
    case CMD.MENU_SET: return a[1] === args[0];
    case CMD.PROJ_NAME: case CMD.POOL: case CMD.LIST: case CMD.LIST2: case CMD.PERFORM: return a[0] === (args[0] || 0);
    case CMD.BACKUP_GET: return a[0] === args[0] && a.slice(2, 7).every((v, i) => v === args[i + 1]);
    case CMD.BACKUP_PUT: return a[0] === args[0] && a[1] === args[1];
    case CMD.UI_SET: return a[1] === args[0] && a[2] === args[1];
    case CMD.FAV_GET: case CMD.FAV_SET:
      return ![0, 3, 4].includes(a[0]) || (a[1] === args[0] && a[2] === args[1] && a[3] === args[2] && a[4] === args[3]);
    case CMD.GET: case CMD.SET: case CMD.DESC: return a[0] === args[0] && a[1] === args[1];
    case CMD.STEP_GET: case CMD.STEP_SET: case CMD.NAMES:
    case CMD.SMP_BEGIN: case CMD.SMP_END: case CMD.SMP_ERASE: case CMD.SMP_MIX: return a[0] === args[0];
    case CMD.SMP_WRITE: return a[0] === args[0] && a[1] === args[1] && a[2] === args[2] && a[3] === args[3];
    case CMD.SONG: return a[0] === args[0];
    case CMD.FM6_GET: case CMD.FM6_PUT: return a[0] === args[0] && a[1] === args[1];
    case CMD.FM6_ERASE: return a[0] === args[0];
    case CMD.PROJECT: return a[0] === args[0] && a[1] === args[1];
    case CMD.UP_LIST: case CMD.UP_GET: case CMD.UP_PUT: case CMD.UP_STORE: case CMD.UP_LOAD: case CMD.UP_ERASE:
    case CMD.TRACK_MIX: case CMD.TRACK_DUMP: return a[0] === args[0];
    case CMD.WATCH: return (a[0] & 1) === (args[0] & 1);   /* bit 1: v4 firmware only */
    case CMD.TRACK_STEP: case CMD.TRACK_PARAM: return a[0] === args[0] && a[1] === args[1];
    case CMD.CAST: return a.length === 3 && a[0] === args[0];   /* (op, on, rc; a record is 21 bytes: Link.onCast) */
    case CMD.PANEL: return a.length === 1 && a[0] === args[0];  /* ((2.7) the op) */
    default: return true;
  }
}

/* strict request/response: one frame in flight, the rest queued. Push frames (CHANGED, RELOAD,
   STEP_CHANGED) can come at any time, also between a request and its reply: they go to onPush. */
/* (2.0.1, #50) the ports a unit may be on, as the installer finds them (fm1ota.js find): an input and an output of the
   same name, connected, the name one a unit can have (macOS can give its port a generic name: the installer found the
   unit, the editor looked for "Felucca" only). "Felucca" first; connect() takes the first pair that answers INFO */
const UNIT_PORT = /fm-1|smk|elite|mke-p37|starry|felucca|composite|sinco|usb-midi/i;
function portPairs(access) {
  const outs = [...access.outputs.values()], pairs = [];
  for (const i of access.inputs.values()) {
    if (i.state === "disconnected" || !UNIT_PORT.test(i.name || "")) continue;
    const o = outs.find((x) => x.name === i.name && x.state !== "disconnected");
    if (o) pairs.push([i, o]);
  }
  return pairs.sort((a, b) => /felucca/i.test(b[0].name) - /felucca/i.test(a[0].name));
}

/* An Akai APC mini mk2 plays the Song tab: its pads and buttons do what the tab's own controls do, its LEDs show the
   device's lists and scenes as they are read back. Columns 1..6: T1..T6, the top row the page's first entry; columns 7,
   8: scenes 1..8, 9..16, top down; the bottom buttons 1..6: T1..T6's MUTE; the side buttons: the top two the page (A..H,
   I..P), the bottom one PLAY; faders 1..6: T1..T6's LEVEL. It has a port for the pads ("Control") and one for its note
   and drum modes ("Notes"). LEDs: a note-on, the status's channel a pad's brightness or blink, the velocity its colour;
   a button's velocity 1 on, 2 flashing */
const APC_PORT = /apc mini mk2/i;
const APC = { MUTE: 100, PAGE: 112, PLAY: 119, FADER: 48, FULL: 0x96, KEPT: 0x92, REST: 0x91, BLINK: 0x9E, BTN: 0x90,
  GREEN: 87, WHITE: 3 };   /* (statuses: 100 %, 50 %, 25 %, blinking 1/4; velocities: the palette's) */
/* the velocities' colours (Akai's APC mini mk2 protocol v1.0). Its SysEx colours aren't used: even values reportedly
   turn a pad off */
const APC_PALETTE = "0000001e1e1e7f7f7fffffffff4c4cff0000590000190000ffbd6cff5400591d00271b00ffff4cffff0059590019190088ff4c54ff001d5900142b004cff4c00ff000059000019004cff5e00ff1900590d0019024cff8800ff5500591d001f124cffb700ff990059350019124cc3ff00a9ff0041520010194c88ff0055ff001d590008194c4cff0000ff000059000019874cff5400ff1900640f0030ff4cffff00ff590059190019ff4c87ff005459001d220013ff150099350079510043640003390000573500547f0000ff00454f2500cc7f7f7f202020ff0000bdff2dafed0664ff09108b0000ff8700a9ff002aff3f00ff7a00ffb21a7d402100ff4a0088e10672ff1500ff003bff2659ff7138ffcc5b8aff3151c6877fe9d31dffff005dff7f00b9b00090ff00835d07392b00144c100d503815152a16205a693c1ca8000ade513dd86a1cffe1269ee12f67b50f1e1e30dcff6b80ffbd9a99ff8e66ff404040757575e0ffffa000003500001ad000074200b9b0003f3100b35f004b1502";
/* the velocity nearest a colour as an editor's token has it (not #rrggbb: white) */
function apcNear(s) {
  const m = /^#([0-9a-f]{6})$/i.exec(String(s).trim());
  if (!m) return APC.WHITE;
  const part = (x, i) => parseInt(x.slice(i, i + 2), 16);
  let best = APC.WHITE, least = Infinity;
  for (let v = 0; v < 128; v++) {
    let d = 0;
    for (let i = 0; i < 6; i += 2) d += (part(m[1], i) - part(APC_PALETTE, v * 6 + i)) ** 2;
    if (d < least) { least = d; best = v; }
  }
  return best;
}
/* its Control port: the first input with an output of its name ((2.5) Windows names the second port, Notes', "MIDIIN2
   (APC mini mk2)" and "MIDIOUT2 (APC mini mk2)": it never pairs, whichever Chrome lists first) */
function apcPorts(access) {
  const free = (p) => p.state !== "disconnected" && APC_PORT.test(p.name || "") && !/notes/i.test(p.name);
  const outs = [...access.outputs.values()].filter(free);
  for (const i of access.inputs.values()) {
    const o = free(i) && outs.find((x) => x.name === i.name);
    if (o) return [i, o];
  }
  return null;
}
/* what a message from it asks for (null: nothing) */
function apcAction([st, d1, d2], page) {
  const kind = st & 0xF0;
  if (kind === 0xB0) return d1 >= APC.FADER && d1 < APC.FADER + 6 ? { do: "level", k: d1 - APC.FADER, v: d2 } : null;
  if (kind !== 0x90 || !d2) return null;
  if (d1 < 64) {
    const c = d1 % 8, row = 7 - (d1 >> 3);
    return c < 6 ? { do: "entry", k: c, e: row + 8 * page } : { do: "scene", s: row + 8 * (c - 6) };
  }
  if (d1 >= APC.MUTE && d1 < APC.MUTE + 6) return { do: "mute", k: d1 - APC.MUTE };
  if (d1 === APC.PAGE || d1 === APC.PAGE + 1) return { do: "page", page: d1 - APC.PAGE };
  return d1 === APC.PLAY ? { do: "play" } : null;
}
/* every LED as the song says: note -> [status, velocity]. Playing is green: an entry on, the next one blinking, the
   scene last recalled or stored. A track's others in its colour at 50 % (a REST 25 %), a scene's white, an empty one
   dark. list, perf: LIST's and PERFORM's replies, or none; tracks: T1..T6's colours as velocities (apcNear) */
function apcLeds(list, perf, page, playing, tracks = []) {
  const m = new Map(), off = [APC.FULL, 0];
  for (let n = 0; n < 64; n++) {
    const c = n % 8, row = 7 - (n >> 3), x = c < 6 && list && list.tracks[c], e = row + 8 * page, en = x && x.ent[e];
    let led = off;
    if (c >= 6) {
      const s = row + 8 * (c - 6);
      if (perf && perf.scenes >> s & 1) led = perf.last === s ? [APC.FULL, APC.GREEN] : [APC.KEPT, APC.WHITE];
    } else if (en) {
      if (x.next === e) led = [APC.BLINK, APC.GREEN];
      else if (x.cur === e) led = [APC.FULL, APC.GREEN];
      else if (en.pat) led = [en.pat === PAT_REST ? APC.REST : APC.KEPT, tracks[c] ?? APC.WHITE];
    }
    m.set(n, led);
  }
  for (let k = 0; k < 6; k++) {
    const y = perf && perf.tracks[k];
    m.set(APC.MUTE + k, [APC.BTN, !y ? 0 : y.staged ? 2 : +y.muted]);
  }
  for (let k = 0; k < 2; k++) m.set(APC.PAGE + k, [APC.BTN, list && page === k ? 1 : 0]);
  m.set(APC.PLAY, [APC.BTN, playing ? 1 : 0]);
  return m;
}

class Link {
  constructor(send, opts = {}) {
    this.sendRaw = send;
    this.q = [];
    this.cur = null;
    this.closed = false;
    this.lastSent = 0;                              /* Date.now() of the last frame sent (WATCH keep-alive) */
    this.timeout = opts.timeout || 300;
    this.onUnknown = opts.onUnknown || (() => {});
    this.onTimeout = opts.onTimeout || (() => {});
    this.onPush = opts.onPush || (() => {});
    this.onGap = opts.onGap || (() => {});         /* (ms) nothing was sent for that long (WATCH may have ended) */
    this.onCast = opts.onCast || (() => {});       /* (Skiff Studio) a cast record (21 bytes) or its overflow (127) */
  }
  get idle() { return !this.cur && !this.q.length; }
  hasQueued(key) { return this.q.some((r) => r.key === key); }
  /* r = [cmd, args]; opt: {timeout, retries, key (coalesce queued requests: the latest args win), front,
     quiet (a timeout is expected: no onTimeout)} */
  request(r, opt = {}) {
    if (this.closed) return Promise.reject(new Error("closed"));
    const [cmd, args] = r;
    if (opt.key) {
      const old = this.q.find((x) => x.key === opt.key);
      if (old) { old.cmd = cmd; old.args = args; return old.promise; }
    }
    let res, rej;
    const promise = new Promise((a, b) => { res = a; rej = b; });
    const item = { cmd, args, key: opt.key, res, rej, promise, quiet: !!opt.quiet,
      timeout: opt.timeout || this.timeout, retries: opt.retries ?? 1 };
    if (opt.front) this.q.unshift(item); else this.q.push(item);
    this.pump();
    return promise;
  }
  pump() {
    if (this.cur || this.closed || !this.q.length) return;
    this.cur = this.q.shift();
    this.fire();
  }
  fire() {
    const c = this.cur;
    const now = Date.now();
    if (this.lastSent && now - this.lastSent > 2500) this.onGap(now - this.lastSent);
    this.lastSent = now;
    try { this.sendRaw(frame(c.cmd, c.args)); } catch (e) { this.finish(null, e); return; }
    c.timer = setTimeout(() => {
      if (this.cur !== c) return;
      if (c.retries-- > 0) { this.fire(); return; }
      if (!c.quiet) this.onTimeout(c.cmd);
      this.finish(null, new Error("timeout (cmd " + c.cmd + ")"));
    }, c.timeout);
  }
  finish(val, err) {
    const c = this.cur;
    if (!c) return;
    clearTimeout(c.timer);
    this.cur = null;
    if (err) c.rej(err); else c.res(val);
    this.pump();
  }
  /* raw incoming MIDI bytes */
  receive(data) {
    const f = unframe(data);
    if (!f) return;                                  /* not ours (notes, clock, other SysEx) */
    if (f.cmd === CMD.CAST && (f.a.length === 21 || (f.a.length === 1 && f.a[0] === 127))) { this.onCast(f.a); return; }
    if (PUSH.has(f.cmd)) { this.onPush(f); return; }
    const c = this.cur;
    if (!c || f.cmd !== c.cmd || !replyMatches(c.cmd, c.args, f.a)) { this.onUnknown(f); return; }
    this.finish(f.a);
  }
  close() {
    this.closed = true;
    const all = (this.cur ? [this.cur] : []).concat(this.q);
    if (this.cur) clearTimeout(this.cur.timer);
    this.cur = null;
    this.q = [];
    for (const r of all) r.rej(new Error("closed"));
  }
}

/* ---- engines and presets as the device lists them ---- */
/* (Skiff phase 6, W4) whether track `tr` may not play engine `e` (INFO 54 01: the light tracks, the engines they may not) */
function lightRefuses(info, tr, e) {
  const l = info && info.light;
  return !!l && ((l.tracks >> (tr | 0)) & 1) === 1 && ((l.engines >> (e | 0)) & 1) === 1;
}

/* an enum value or a preset named like another is an alias kept for stored numbers: the device loads the original,
   the lists hide the alias (shown when set). The original: the first entry when it has that name (SAMPLE / GRAIN 1
   and 4, once TRANH and PERC: PIANO 0), else the last with it (DRUM KIT 1..3, once HAND CYM H+CYM: 66 10 77 at 6 5 8;
   EDITOR_PROTOCOL.md). -> the original's index */
function aliasOf(names, i) {
  if (names[i] === "-") return i;                 /* (reserved numbers, not one another's) */
  if (!names || names[i] == null) return i;
  if (names[i] === "NEAREST") return names.indexOf("NEAREST");   /* (Skipp 0.9.5) KEYS: 3 and 4, once SEQ and SEQ+T, are 1 */
  const k = names[0] === names[i] ? 0 : names.lastIndexOf(names[i]);
  return k >= 0 ? k : i;
}

/* the order the device shows its engines in (src/engines.c ENGINE_ORDER): the lists here follow it, the protocol keeps
   the engine numbers. engineOrder(names): the indices of names in that order, "-" (a reserved number) left out; a name
   the list does not know (another firmware) follows in index order */
const ENGINE_ORDER = ["ANALOG", "FM6", "DIGITAL", "PHASE", "LOFI", "SAMPLE", "VOICE", "TRIO", "WHEEL", "GRAIN", "PHYS", "NOISE",
  "SLICE", "DRUM", "DRUM-X"];
function engineOrder(names) {
  const rank = (n) => { const k = ENGINE_ORDER.indexOf(n); return k < 0 ? ENGINE_ORDER.length : k; };
  return (names || []).map((n, i) => i).filter((i) => names[i] !== "-")
    .sort((a, b) => rank(names[a]) - rank(names[b]) || a - b);
}
