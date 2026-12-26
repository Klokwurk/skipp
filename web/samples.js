// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
//
// User samples, shared by the editor (editor.html, its Samples tab) and the phone sampler (sampler/): reading, trimming
// and resampling sounds, the slot format of the FM-1 (SMP_* in EDITOR_PROTOCOL.md), packs, and the recorder's worklet.
// A plain script, loaded before the page's own; no page elements in here, so web/test_web.mjs runs it whole.
"use strict";

/* DRUM's lanes and the note each one plays */
const LANES = ["KICK", "SNARE", "CLAP", "HATCL", "HATOP", "TOM", "RIM", "BELL"];
const LANE_NOTE = [36, 38, 39, 42, 46, 45, 37, 56];

/* ---------------------------------------------------------- user samples --- */
/* A port of tools/sampleio.py (read_any_wav, resample, to_int16, ima_encode, user_slot),
   byte for byte: web/test_web.mjs compares them. */
const SMP = { SLOT_SIZE: 0x14000, DATA_OFF: 512, RATE: 22050, HDR_LEN: 32 + 16 * 28, MAX_ZONES: 16,
  MIX0: () => [...new Array(16).fill(127), ...new Array(32).fill(0)] };   /* ((#21) every sound as uploaded) */
SMP.MAX_DATA = SMP.SLOT_SIZE - SMP.DATA_OFF;

/* groups of up to 7 bytes, each preceded by their top bits */
function pack7(b) {
  const out = [];
  for (let i = 0; i < b.length; i += 7) {
    const g = Array.from(b.slice(i, i + 7));
    out.push(g.reduce((m, x, j) => m | (((x >> 7) & 1) << j), 0));
    for (const x of g) out.push(x & 0x7F);
  }
  return out;
}
function unpack7(a) {
  const out = [];
  for (let i = 0; i < a.length; i += 8) {
    const top = a[i];
    for (let j = 0; j < 7 && i + 1 + j < a.length; j++) out.push(a[i + 1 + j] | (((top >> j) & 1) << 7));
  }
  return Uint8Array.from(out);
}

const CRC_TABLE = (() => {
  const t = new Uint32Array(256);
  for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1; t[n] = c >>> 0; }
  return t;
})();
function crc32(b) { let c = 0xFFFFFFFF; for (let i = 0; i < b.length; i++) c = CRC_TABLE[(c ^ b[i]) & 0xFF] ^ (c >>> 8); return (c ^ 0xFFFFFFFF) >>> 0; }

const IMA_STEP = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88,
  97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
  724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660,
  4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818,
  18500, 20350, 22385, 24623, 27086, 29794, 32767];
const IMA_IDX = [-1, -1, -1, -1, 2, 4, 6, 8];
/* IMA ADPCM, 4 bit, low nibble first, from predictor 0 / index 0 -> {data, pred, idx} (state at loopStart) */
function imaEncode(s, loopStart = 0) {
  let pred = 0, idx = 0, atLoop = [0, 0];
  const nib = new Uint8Array(s.length + (s.length & 1));
  for (let n = 0; n < s.length; n++) {
    if (n === loopStart) atLoop = [pred, idx];
    const step = IMA_STEP[idx];
    let diff = s[n] - pred, code = 0;
    if (diff < 0) { code = 8; diff = -diff; }
    let vd = step >> 3;
    if (diff >= step) { code |= 4; diff -= step; vd += step; }
    if (diff >= step >> 1) { code |= 2; diff -= step >> 1; vd += step >> 1; }
    if (diff >= step >> 2) { code |= 1; vd += step >> 2; }
    pred = Math.max(-32768, Math.min(32767, code & 8 ? pred - vd : pred + vd));
    idx = Math.max(0, Math.min(88, idx + IMA_IDX[code & 7]));
    nib[n] = code;
  }
  const out = new Uint8Array(nib.length >> 1);
  for (let k = 0; k < nib.length; k += 2) out[k >> 1] = nib[k] | (nib[k + 1] << 4);
  return { data: out, pred: atLoop[0], idx: atLoop[1] };
}

/* WAV: PCM 8/16/24/32 or float, any channel count, mixed to mono -> {sr, x} (gen_samples.read_any_wav) */
function parseWav(buf) {
  const d = new Uint8Array(buf), v = new DataView(d.buffer, d.byteOffset, d.byteLength);
  const id = (i) => String.fromCharCode(d[i], d[i + 1], d[i + 2], d[i + 3]);
  if (d.length < 12 || id(0) !== "RIFF" || id(8) !== "WAVE") throw new Error("not a WAV file");
  let i = 12, fmt = null, data = null;
  while (i + 8 <= d.length) {
    const cid = id(i), n = v.getUint32(i + 4, true);
    if (cid === "fmt ") {
      let tag = v.getUint16(i + 8, true);
      const ch = v.getUint16(i + 10, true), sr = v.getUint32(i + 12, true), bits = v.getUint16(i + 22, true);
      if (tag === 0xFFFE) tag = v.getUint16(i + 32, true);
      fmt = { tag, ch, sr, bits };
    } else if (cid === "data") {
      data = [i + 8, Math.min(d.length, i + 8 + n)];
      break;
    }
    i += 8 + n + (n & 1);
  }
  if (!fmt || !data) throw new Error("WAV without fmt/data");
  const { tag, ch, sr, bits } = fmt, bps = bits >> 3, frame = bps * ch;
  if (!(tag === 1 || tag === 3) || !bps || !ch) throw new Error("unsupported WAV format");
  const nfr = Math.floor((data[1] - data[0]) / frame), x = new Float64Array(nfr);
  for (let f = 0; f < nfr; f++) {
    let acc = 0;
    for (let c = 0; c < ch; c++) {
      const o = data[0] + f * frame + c * bps;
      let s;
      if (tag === 3) s = bps === 4 ? v.getFloat32(o, true) : v.getFloat64(o, true);
      else if (bps === 2) s = v.getInt16(o, true) / 32768;
      else if (bps === 3) s = (((d[o] | (d[o + 1] << 8) | (d[o + 2] << 16)) << 8) >> 8) / 8388608;
      else if (bps === 4) s = v.getInt32(o, true) / 2147483648;
      else s = (d[o] - 128) / 128;
      acc += s;
    }
    x[f] = acc / ch;
  }
  return { sr, x };
}

/* gen_samples.resample: moving average over the ratio, then linear interpolation */
function resample(x, sr, to) {
  if (sr === to) return Array.from(x);
  if (sr > to) {
    const k = Math.max(1, pyRound(sr / to));
    if (k > 1) {
      const y = new Array(x.length);
      for (let i = 0; i < x.length; i++) { let s = 0; for (let j = i; j < Math.min(x.length, i + k); j++) s += x[j]; y[i] = s / k; }
      x = y;
    }
  }
  const step = sr / to, out = [];
  let p = 0;
  while (p < x.length - 1) { const i = Math.floor(p), f = p - i; out.push(x[i] * (1 - f) + x[i + 1] * f); p += step; }
  return out;
}
function pyRound(v) { const f = Math.floor(v), r = v - f; return r > 0.5 ? f + 1 : r < 0.5 ? f : (f % 2 ? f + 1 : f); }

/* mono float -> int16, peak (x's own, or pk: one gain for several) normalised to 30000 */
function normalize(x, pk = 0) {
  if (!pk) { pk = 1e-9; for (const v of x) pk = Math.max(pk, Math.abs(v)); }
  return Int16Array.from(x, (v) => Math.max(-32768, Math.min(32767, Math.trunc(v / pk * 30000))));
}

/* a trimmed sample: raw (mono float at SMP.RATE) from a to b, a fade of FADE samples at both cut ends
 * (no click where the sound was cut; none at the file's own start and end), normalised */
const FADE = 44;                                     /* 2 ms at 22050 Hz */
function cutFade(raw, a, b) {
  a = Math.max(0, Math.min(raw.length - 1, a | 0));
  b = Math.max(a + 1, Math.min(raw.length, b | 0));
  const x = Float64Array.from(raw.subarray ? raw.subarray(a, b) : raw.slice(a, b));
  const n = Math.min(FADE, x.length >> 1);
  for (let i = 0; i < n; i++) {
    const g = i / n;
    if (a > 0) x[i] *= g;
    if (b < raw.length) x[x.length - 1 - i] *= g;
  }
  return x;
}
/* the zero crossing of raw nearest to i, at most reach samples away; i itself when there is none */
function nearZero(raw, i, reach = 220) {
  for (let d = 0; d <= reach; d++) for (const j of d ? [i - d, i + d] : [i])
    if (j > 0 && j < raw.length && (raw[j] === 0 || raw[j - 1] < 0 !== raw[j] < 0)) return j;
  return i;
}
const takeSample = (raw, a, b) => normalize(cutFade(raw, a, b));

/* an envelope over a cut sound (mono float) -> a new one: env {a, d, r in seconds, s 0..1}, up over a, down to s over d, held,
 * out over r at the end; times that don't fit are shortened together */
function shapeSound(x, env) {
  if (!env) return x;
  const n = x.length, k = Math.min(1, n / Math.max(1, (env.a + env.d + env.r) * SMP.RATE)) * SMP.RATE;
  const a = env.a * k, d = env.d * k, r = env.r * k;
  return Float64Array.from(x, (v, i) => v * (i < a ? i / a : i < a + d ? 1 - (1 - env.s) * (i - a) / d : env.s) * (i > n - r ? (n - i) / r : 1));
}

/* where sounds start in raw[a, b): a rise in loudness over the 60 ms before it, sens 0..1 (more finds more), 80 ms apart at
 * least, max of them at most (the strongest), a itself always the first -> sample positions, in order */
function findHits(raw, a, b, sens = 0.5, max = 16) {
  const H = 128, n = Math.floor((b - a) / H), all = new Float64Array(n), bright = new Float64Array(n), hits = [];
  for (let i = 0; i < n; i++) {
    let s = 0, d = 0;
    for (let j = a + i * H; j < a + (i + 1) * H; j++) { s += raw[j] ** 2; d += (raw[j] - (j > a ? raw[j - 1] : raw[j])) ** 2; }
    all[i] = Math.sqrt(s / H); bright[i] = Math.sqrt(d / H);
  }
  const rise = 1.3 + 4 * (1 - sens) ** 2, far = Math.round(0.08 * SMP.RATE / H), back = Math.round(0.06 * SMP.RATE / H);
  /* how far window i jumps above the 60 ms before it, as a part of the loudest window; 0: no hit */
  const jump = (e) => {
    const top = e.reduce((m, v) => Math.max(m, v), 0), floor = top * (0.02 + 0.2 * (1 - sens));
    return (i) => {
      let was = 0;
      for (let j = Math.max(0, i - back); j < i; j++) was += e[j] / Math.min(i, back);
      return e[i] < floor || e[i] < was * rise + top * 0.01 ? 0 : (e[i] - was) / top;
    };
  };
  const loud = jump(all), clear = jump(bright);
  for (let i = far; i < n; i++) {
    const by = Math.max(loud(i), clear(i));
    if (by && (!hits.length || i - hits[hits.length - 1].i >= far)) hits.push({ i, by });
  }
  const best = hits.sort((x, y) => y.by - x.by).slice(0, max - 1).map((h) => a + (h.i - 1) * H);
  return [a, ...best.sort((x, y) => x - y)];
}

/* (#35) a DRUM KIT for a user slot: rows by lane (LANES), each null or {raw, a, b, lvl 0..1} -> buildSlot's zones,
 * each on its lane's key only (DRUM plays the zone holding its lane's note); one gain for the whole kit (its
 * loudest at 30000), so the files keep their levels to each other, times lvl */
function kitZones(rows) {
  const xs = rows.map((r) => r && cutFade(r.raw, r.a, r.b).map((v) => v * r.lvl));
  let pk = 1e-9;
  for (const x of xs) if (x) for (const v of x) pk = Math.max(pk, Math.abs(v));
  return xs.flatMap((x, i) => x ? [{ s: normalize(x, pk), root: LANE_NOTE[i], lo: LANE_NOTE[i], hi: LANE_NOTE[i] }] : []);
}

/* a trimming view [v0, v1) of n samples: zoomed by factor (< 1 in) around the fraction at of the
 * view, then moved by pan views; at least 256 samples (~12 ms), inside [0, n) */
function zoomView(n, v0, v1, at, factor, pan) {
  const min = Math.min(n, 256);
  let span = Math.round(Math.max(min, Math.min(n, (v1 - v0) * factor)));
  let c = v0 + at * (v1 - v0) + pan * span;         /* the sample under the pointer stays under it */
  let a = Math.round(c - at * span);
  a = Math.max(0, Math.min(n - span, a));
  return [a, a + span];
}

/* where the sound is: the first and last sample above rel x the peak, with a 5 ms pre-roll and a
 * 20 ms tail; [0, length] for silence */
function autoTrim(raw, rel = 0.02) {
  let pk = 0;
  for (const v of raw) pk = Math.max(pk, Math.abs(v));
  if (!pk) return [0, raw.length];
  const th = pk * rel;
  let a = 0, b = raw.length - 1;
  while (a < raw.length && Math.abs(raw[a]) < th) a++;
  while (b > a && Math.abs(raw[b]) < th) b--;
  return [Math.max(0, a - Math.round(SMP.RATE * 0.005)), Math.min(raw.length, b + 1 + Math.round(SMP.RATE * 0.02))];
}

/* root from a file name like "piano_C4" or "F#3" (C4 = 60), else 60 (sampleio.note_from_name) */
function rootFromName(name) {
  const m = /(?<![A-Za-z])([A-G])([#b]?)(-?\d)(?!\d)/.exec(name);
  if (!m) return 60;
  const n = { C: 0, D: 2, E: 4, F: 5, G: 7, A: 9, B: 11 }[m[1]] + (m[2] === "#" ? 1 : m[2] === "b" ? -1 : 0) + (parseInt(m[3], 10) + 1) * 12;
  return Math.max(0, Math.min(127, n));
}

/* zones: [{s: Int16Array (22050 Hz), root, lo?, hi?}] -> {hdr (480 B), data, zones} (sampleio.user_slot) */
function buildSlot(name, zonesIn) {
  const zones = [], parts = [];
  let len = 0;
  for (const z of zonesIn) {
    const e = imaEncode(z.s, 0);
    zones.push({ off: len, n: z.s.length, ls: 0, le: z.s.length - 1, root: z.root, lo: z.lo ?? null, hi: z.hi ?? null, pred: e.pred, idx: e.idx,
      mix: z.mix });                                 /* ((#21) its LEVEL, REV, DLY: in the slot's order after the sort) */
    parts.push(e.data);
    len += e.data.length;
  }
  const data = new Uint8Array(len);
  let o = 0;
  for (const p of parts) { data.set(p, o); o += p.length; }
  if (len > SMP.MAX_DATA) throw new Error(`too long: ${len} B (max ${SMP.MAX_DATA} B)`);
  if (!zones.length || zones.length > SMP.MAX_ZONES) throw new Error("1..16 files per slot");
  zones.sort((a, b) => a.root - b.root);
  zones.forEach((z, j) => {
    if (z.lo == null) {
      z.lo = j === 0 ? 0 : Math.floor((zones[j - 1].root + z.root) / 2) + 1;
      z.hi = j === zones.length - 1 ? 127 : Math.floor((z.root + zones[j + 1].root) / 2);
    }
  });
  const hdr = new Uint8Array(SMP.HDR_LEN), v = new DataView(hdr.buffer);
  v.setUint32(0, 0x504D5346, true);
  v.setUint16(4, 1, true);
  hdr[6] = zones.length;
  const nm = String(name).toUpperCase().replace(/[^\x20-\x7E]/g, "").slice(0, 8);
  for (let i = 0; i < nm.length; i++) hdr[8 + i] = nm.charCodeAt(i);
  v.setUint32(16, len, true);
  v.setUint32(20, crc32(data), true);
  const rate = pyRound(SMP.RATE / 44100 * 65536);
  zones.forEach((z, j) => {
    const b = 32 + j * 28;
    [z.off, z.n, z.ls, z.le, rate].forEach((x, k) => v.setUint32(b + k * 4, x >>> 0, true));
    v.setInt16(b + 20, z.root * 16, true);
    v.setInt16(b + 22, z.pred, true);
    hdr[b + 24] = z.idx; hdr[b + 25] = z.lo; hdr[b + 26] = z.hi; hdr[b + 27] = 0;
  });
  return { hdr, data, zones };
}

/* writes a built slot to USR(k + 1): rq sends a request (protocol.js), tell(bytes done) after each piece. The device stops
   its transport first; the slot is empty from the first piece until the last is in */
const SMP_RC = { 1: "size", 2: "header", 3: "data CRC", 4: "flash", 5: "zones" };
async function sendSlot(rq, k, { hdr, data }, tell = () => {}) {
  let r = parse[CMD.SMP_BEGIN](await rq(req.smpBegin(k), { timeout: 1000, retries: 0 }));
  if (r.rc) throw new Error("begin rc " + r.rc);
  for (let off = 0; off < data.length; off += 256) {
    const a = SMP.DATA_OFF + off;
    const w = parse[CMD.SMP_WRITE](await rq(req.smpWrite(k, a, data.subarray(off, off + 256)), { timeout: 1000, retries: 1 }));
    if (w.rc) throw new Error(`write at 0x${a.toString(16)} rc ${w.rc}`);
    tell(Math.min(data.length, off + 256));
  }
  r = parse[CMD.SMP_END](await rq(req.smpEnd(k, hdr), { timeout: 2000, retries: 0 }));
  if (r.rc) throw new Error(`end rc ${r.rc} (${SMP_RC[r.rc] || "?"})`);
}

/* ---- the sounds of a slot, files, packs, the recorder --- */
/* auto key split, as in buildSlot (for the preview) */
function splitKeys(files) {
  const z = files.map((f, i) => ({ i, root: f.root })).sort((a, b) => a.root - b.root);
  const out = [];
  z.forEach((x, j) => {
    out[x.i] = [j === 0 ? 0 : Math.floor((z[j - 1].root + x.root) / 2) + 1, j === z.length - 1 ? 127 : Math.floor((x.root + z[j + 1].root) / 2)];
  });
  return out;
}

async function decodeFile(f) {
  const buf = await f.arrayBuffer();
  let x;
  try {
    const w = parseWav(buf);
    x = resample(w.x, w.sr, SMP.RATE);
  } catch (e) {                                     /* not a plain WAV: let the browser decode it */
    const Ctx = window.OfflineAudioContext || window.webkitOfflineAudioContext;
    const ab = await new Ctx(1, 1, SMP.RATE).decodeAudioData(buf.slice(0));
    x = new Float64Array(ab.length);
    for (let c = 0; c < ab.numberOfChannels; c++) { const d = ab.getChannelData(c); for (let i = 0; i < d.length; i++) x[i] += d[i] / ab.numberOfChannels; }
  }
  if (!x.length) throw new Error("no audio");
  const raw = Float64Array.from(x);                 /* kept for trimming: s is raw[a, b) (takeSample) */
  return { fname: f.name, raw, a: 0, b: raw.length, s: takeSample(raw, 0, raw.length),
           root: rootFromName(f.name.replace(/\.[^.]*$/, "")) };
}

/* a draft as a pack: a .zip of library.json and its WAVs, what skipp-samples' form takes (tools/check_pack.py there) */
function zipStore(files) {                           /* [{name, data: Uint8Array}] -> a .zip, stored */
  const out = [], dir = [];
  let off = 0;
  for (const f of files) {
    const name = new TextEncoder().encode(f.name), h = new DataView(new ArrayBuffer(46)), n = f.data.length;
    h.setUint32(0, 0x02014B50, true); h.setUint16(4, 20, true); h.setUint16(6, 20, true); h.setUint16(8, 0x800, true);
    h.setUint16(14, 0x21, true);                      /* (1980-01-01: a pack says nothing of when) */
    h.setUint32(16, crc32(f.data), true); h.setUint32(20, n, true); h.setUint32(24, n, true);
    h.setUint16(28, name.length, true); h.setUint32(42, off, true);
    const c = new Uint8Array(h.buffer), l = new Uint8Array(30);
    l.set([0x50, 0x4B, 3, 4]); l.set(c.subarray(6, 32), 4);
    out.push(l, name, f.data); dir.push(c, name);
    off += 30 + name.length + n;
  }
  const size = dir.reduce((a, x) => a + x.length, 0), e = new DataView(new ArrayBuffer(22));
  e.setUint32(0, 0x06054B50, true); e.setUint16(8, files.length, true); e.setUint16(10, files.length, true);
  e.setUint32(12, size, true); e.setUint32(16, off, true);
  const all = [...out, ...dir, new Uint8Array(e.buffer)], z = new Uint8Array(off + size + 22);
  let o = 0;
  for (const x of all) { z.set(x, o); o += x.length; }
  return z;
}
function wavOf(s) {                                  /* Int16Array at SMP.RATE -> a mono 16-bit .wav */
  const v = new DataView(new ArrayBuffer(44 + s.length * 2)), w = (o, x) => [...x].forEach((c, i) => v.setUint8(o + i, c.charCodeAt(0)));
  w(0, "RIFF"); v.setUint32(4, 36 + s.length * 2, true); w(8, "WAVEfmt "); v.setUint32(16, 16, true); v.setUint16(20, 1, true);
  v.setUint16(22, 1, true); v.setUint32(24, SMP.RATE, true); v.setUint32(28, SMP.RATE * 2, true); v.setUint16(32, 2, true);
  v.setUint16(34, 16, true); w(36, "data"); v.setUint32(40, s.length * 2, true);
  s.forEach((x, i) => v.setInt16(44 + i * 2, x, true));
  return new Uint8Array(v.buffer);
}
/* -> {name, files, bytes} of the .zip, or {err: a text key} */
function packOf(d, p) {
  const clean = (x, n) => String(x || "").replace(/\s+/g, " ").trim().slice(0, n);
  const m = { id: "", name: d.name.trim(), title: clean(p.title, 40), about: clean(p.about, 120), author: clean(p.author, 60),
              kind: d.asKit ? "kit" : d.files.length === 1 && p.loop ? "loop" : "keys", files: [] };
  if (!m.title || !m.about || !m.author) return { err: "packNeed" };
  if (!/^[A-Z0-9][A-Z0-9 ._+&-]*$/.test(m.name)) return { err: "packName" };
  m.id = m.title.toLowerCase().normalize("NFKD").replace(/[^a-z0-9]+/g, "-").slice(0, 24).replace(/^-+|-+$/g, "");
  if (!m.id) return { err: "packTitle" };
  const wavs = [];
  const add = (file, s, at) => { m.files.push({ file, ...at }); wavs.push({ name: file, data: wavOf(s) }); };
  if (m.kind === "kit") {
    for (const z of kitZones(d.kit)) { const lane = LANES[LANE_NOTE.indexOf(z.root)]; add(`${lane}.wav`, z.s, { lane }); }
  } else if (m.kind === "loop") add("loop.wav", d.files[0].s, {});
  else {
    const fs = d.files.slice().sort((a, b) => a.root - b.root);
    if (fs.some((f, i) => i && f.root === fs[i - 1].root)) return { err: "packRoots" };
    for (const f of fs) add(`${String(f.root).padStart(3, "0")}.wav`, f.s, { root: f.root });
  }
  return { name: `${m.id}.zip`, files: [{ name: "library.json", data: new TextEncoder().encode(JSON.stringify(m, null, 1)) }, ...wavs] };
}

/* raw PCM from a microphone, mixed to mono (an AudioWorklet; the page gives it a blob: address) */
const REC_WORKLET = `registerProcessor("felucca-rec", class extends AudioWorkletProcessor {
  process(inputs) {
    const i = inputs[0];
    if (i && i.length && i[0].length) {
      const n = i[0].length, m = new Float32Array(n);
      for (let c = 0; c < i.length; c++) for (let k = 0; k < n; k++) m[k] += i[c][k] / i.length;
      this.port.postMessage(m, [m.buffer]);
    }
    return true;
  }
});`;
