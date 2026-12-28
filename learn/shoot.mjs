// SPDX-License-Identifier: GPL-3.0-only
// Learn Skipp's own pictures: the browser build (build/emu/felucca.wasm) driven in Node through a chapter's presses,
// the unit's screen kept after each step (web/learn/img/<chapter>/<step>.png, 240 x 240).
// Run by web/learn/shoot.sh:  node web/learn/shoot.mjs WASM OUT_DIR LOOP.wav DRIVE.img [CHAPTER]
import fs from "fs";
import path from "path";
import zlib from "zlib";

const [wasmPath, outDir, wavPath, imgPath, only] = process.argv.slice(2);
if (!imgPath) { console.error("run web/learn/shoot.sh"); process.exit(1); }
const bytes = fs.readFileSync(wasmPath);
const B = { FX: 0, SEL: 1, ENV: 2, LFO: 3, EDIT: 4, GLO: 5, HOME: 6, SAVE: 7, ARP: 8, SEQ: 9, PLAY: 10, REC: 11, OCTDN: 12, OCTUP: 13 };
const E = { SELECT: 0, ALGO: 1, PRESETS: 2, K1: 3, K2: 4, K3: 5, K4: 6 };
const NOTE = { C: 0, D: 2, E: 4, F: 5, G: 7, A: 9, B: 11 };
const key = (n) => 1 << (12 * (+n.at(-1) + 1) + NOTE[n[0]] + (n[1] === "#" ? 1 : 0) - 53);     // F3 is key 0

function png(fb) {                                    // RGB565, high byte first -> an RGB PNG
  const raw = Buffer.alloc(240 * 721);
  for (let y = 0, o = 0; y < 240; y++) {
    raw[o++] = 0;
    for (let x = 0; x < 240; x++) {
      const v = fb[y * 240 + x], c = (v >> 8) | ((v & 255) << 8), r = c >> 11, g = (c >> 5) & 63, b = c & 31;
      raw[o++] = (r << 3) | (r >> 2); raw[o++] = (g << 2) | (g >> 4); raw[o++] = (b << 3) | (b >> 2);
    }
  }
  const chunk = (type, data) => {
    const body = Buffer.concat([Buffer.from(type), data]), out = Buffer.alloc(body.length + 8);
    out.writeUInt32BE(data.length, 0); body.copy(out, 4); out.writeUInt32BE(zlib.crc32(body) >>> 0, body.length + 4);
    return out;
  };
  const head = Buffer.alloc(13);
  head.writeUInt32BE(240, 0); head.writeUInt32BE(240, 4); head[8] = 8; head[9] = 2;
  return Buffer.concat([Buffer.from("\x89PNG\r\n\x1a\n", "latin1"), chunk("IHDR", head), chunk("IDAT", zlib.deflateSync(raw)), chunk("IEND", Buffer.alloc(0))]);
}

async function unit() {
  const { instance: { exports: ex } } = await WebAssembly.instantiate(bytes, {});
  ex._initialize(); ex.web_nor_erase(); ex.web_boot();
  const d = { ex, held: 0 };
  d.wait = (ms) => { for (let n = Math.round(ms * 44.1); n > 0; n -= 128) ex.web_render(Math.min(128, n)); };
  d.hold = (...b) => { for (const x of b) d.held |= 1 << B[x]; ex.web_buttons(d.held); d.wait(80); };
  d.free = (...b) => { for (const x of b) d.held &= ~(1 << B[x]); ex.web_buttons(d.held); d.wait(80); };
  d.tap = (b) => { d.hold(b); d.free(b); };
  d.key = (n, ms = 80) => { ex.web_keys(key(n)); d.wait(ms); ex.web_keys(0); d.wait(60); };
  d.turn = (k, n) => { for (let i = 0; i < Math.abs(n); i++) { ex.web_enc(E[k], Math.sign(n)); d.wait(40); } };
  d.shot = (name) => {
    const f = path.join(outDir, name + ".png");
    fs.mkdirSync(path.dirname(f), { recursive: true });
    fs.writeFileSync(f, png(new Uint16Array(ex.memory.buffer, ex.web_screen(), 57600)));
  };
  d.wait(1500);
  return d;
}

// a loop recorded over USB: 44.1 kHz stereo packets, as the unit's USB side hands them on
const wav = fs.readFileSync(wavPath), at = wav.indexOf("data") + 8, channels = wav.readUInt16LE(22), rate = wav.readUInt32LE(24);
const loop = Array.from({ length: Math.floor((wav.length - at) / 2 / channels) }, (_, i) => wav.readInt16LE(at + 2 * channels * i));
function feed(d, ms) {
  const buf = new Int16Array(d.ex.memory.buffer, d.ex.shoot_pcm(), 256);
  for (let t = 0; t < ms * 44.1; t += 44) {
    for (let i = 0; i < 44; i++) buf[2 * i] = buf[2 * i + 1] = loop[Math.floor((t + i) * rate / 44100) % loop.length];
    d.ex.shoot_feed(44);
    d.wait(1);
  }
}
// a bass line on track 1
function bass(d) {
  d.tap("SEQ"); d.tap("REC");
  for (const n of ["A3", null, "A3", null, "C4", null, "A3", "G3", null, "A3", null, "E4", "C4", null, "G3", null]) n ? d.key(n) : d.turn("PRESETS", 1);
  d.tap("REC");
}
const ex_hold = (d, n, ms) => { d.ex.web_keys(key(n)); d.wait(ms); d.ex.web_keys(0); d.wait(60); };
const settle = (d) => d.wait(1600);                   // a footer message gone

const chapters = {
  async song() {
    const d = await unit();
    bass(d); d.tap("HOME"); d.tap("PLAY"); d.wait(900);
    d.hold("OCTUP"); d.wait(700); d.shot("song/loop");
    d.key("G3"); d.wait(150); d.shot("song/vary");
    d.free("OCTUP"); d.tap("SEQ"); d.turn("PRESETS", 4); d.turn("K1", 5); d.turn("PRESETS", 7); d.turn("K1", -3); settle(d);
    d.shot("song/change");
    d.hold("OCTUP"); d.wait(500); d.key("A3"); d.wait(200); d.shot("song/more"); d.free("OCTUP");
    settle(d); d.hold("OCTUP"); d.wait(500); d.key("F3"); d.wait(150); d.shot("song/switch"); d.free("OCTUP"); d.wait(2500);
    d.hold("OCTUP"); d.wait(500); d.tap("EDIT"); for (const n of ["F3", "G3", "F3", "A3"]) { d.key(n); d.wait(120); } d.wait(200); d.shot("song/order");
    d.tap("EDIT"); settle(d); d.key("A#3"); d.wait(200); d.shot("song/places"); d.key("A#3"); settle(d);
    d.turn("K3", 1); d.wait(1000); d.shot("song/knobs"); d.turn("K3", -2);
    d.turn("K4", 1); d.free("OCTUP"); settle(d); d.tap("HOME"); d.turn("K1", -20); d.turn("K2", 12); settle(d);
    d.hold("OCTUP"); d.wait(700); d.shot("song/mods"); d.turn("K4", -1); d.turn("K3", 1); d.wait(200); d.free("OCTUP"); d.tap("SEQ"); d.hold("OCTUP"); d.wait(500);
    d.tap("EDIT"); d.key("F3"); d.free("OCTUP"); d.wait(2500);
    d.turn("SELECT", 4); d.wait(300); settle(d); d.shot("song/page");
    d.turn("K4", 1); d.wait(250); d.shot("song/launch"); d.turn("K4", -1);
    d.turn("K1", -1); settle(d); d.turn("K3", 1); d.wait(250); d.shot("song/join");
    d.turn("K3", -1); settle(d);
    d.hold("OCTUP"); d.wait(500); d.key("B3"); d.wait(400); d.free("OCTUP"); d.wait(300); d.hold("OCTUP"); d.wait(500); d.key("F3"); d.wait(2600); d.hold("EDIT"); d.key("B3"); d.free("EDIT"); d.wait(150); d.shot("song/delete"); d.free("OCTUP"); settle(d);
    d.tap("PLAY"); d.wait(3500); d.tap("SAVE"); d.turn("SELECT", 1); settle(d); d.shot("song/kept");
  },
  async perform() {
    const d = await unit();
    bass(d); d.tap("HOME"); d.tap("PLAY"); d.wait(900);
    d.hold("OCTUP"); d.wait(500); d.key("G3"); d.wait(300); d.free("OCTUP"); settle(d);
    d.hold("ARP"); d.wait(700); d.shot("perform/layer"); d.free("ARP");
    d.hold("OCTDN"); d.tap("ARP"); d.free("OCTDN"); d.wait(300); d.shot("perform/keep-open"); settle(d);
    d.turn("SELECT", 1); d.wait(200); d.shot("perform/launch-point"); settle(d);
    d.key("G#3"); d.wait(100); d.shot("perform/mutes"); d.wait(2600);
    d.key("A#3"); d.wait(100); d.tap("OCTDN"); d.wait(100); d.shot("perform/cancel"); settle(d);
    d.hold("SAVE"); d.key("F3"); d.wait(100); d.shot("perform/store"); d.free("SAVE"); settle(d); d.shot("perform/scenes");
    d.key("G#3"); d.wait(2600); d.key("F3"); d.wait(100); d.shot("perform/recall"); d.wait(2600);
    d.turn("K1", 14); d.wait(60); d.shot("perform/throws"); d.wait(4000);
    d.tap("ARP"); d.wait(300); settle(d); d.shot("perform/close");
  },
  async find() {
    const d = await unit();
    d.hold("OCTDN"); d.wait(900); d.shot("find-your-way/shift");
  },
  async sampling() {
    const d = await unit();
    d.turn("ALGO", 4); d.wait(300); d.shot("sampling/track");
    d.hold("OCTDN"); d.tap("REC"); d.free("OCTDN"); d.wait(300);
    d.ex.shoot_usb(1); d.wait(300); d.shot("sampling/recorder");
    d.tap("REC"); feed(d, 900); d.shot("sampling/record");
    feed(d, 1090); d.tap("REC"); d.wait(500);
    d.turn("K3", 30); d.turn("K4", -30); d.wait(300); d.shot("sampling/trim");
    d.hold("OCTDN"); d.turn("K2", -5); d.turn("K3", 1); d.wait(300); d.shot("sampling/more");
    d.turn("K2", 5); d.turn("K3", -1); d.free("OCTDN");
    d.tap("SAVE"); d.wait(600); d.shot("sampling/save");
    d.turn("K1", 1); d.turn("K2", 3); d.wait(300); d.shot("sampling/chop");
    d.turn("K2", -3); d.turn("K1", -1);
    d.tap("HOME"); settle(d); d.tap("EDIT"); d.turn("SELECT", 1); settle(d);
    d.turn("K2", 24); d.turn("K4", -16); settle(d); d.shot("sampling/tone");
    d.tap("ENV"); d.turn("K2", -12); d.turn("K3", -127); settle(d); d.shot("sampling/env");
    d.tap("HOME"); d.hold("HOME"); d.wait(800); d.free("HOME"); d.wait(300);
    d.turn("ALGO", 2); d.wait(200); d.turn("PRESETS", 1); d.wait(300);
    const img = fs.readFileSync(imgPath);
    new Uint8Array(d.ex.memory.buffer, d.ex.shoot_drive(), img.length).set(img);
    d.tap("OCTUP"); d.tap("OCTUP"); d.wait(300); d.shot("sampling/drive");
    d.tap("HOME"); d.wait(300); d.hold("OCTDN"); d.tap("REC"); d.free("OCTDN"); d.wait(300);
    d.ex.shoot_plug(1); d.wait(500); d.shot("sampling/files");
    d.turn("PRESETS", 1); d.wait(200);
    d.tap("PLAY"); d.wait(1500); d.shot("sampling/loaded");
  },
  async kit() {                                       // a kit from one take: its lanes' second sounds
    const d = await unit();
    d.turn("ALGO", 3); d.wait(300);
    d.hold("OCTDN"); d.tap("REC"); d.free("OCTDN"); d.wait(300);
    d.ex.shoot_usb(1); d.wait(300); d.shot("sampling/drum");
    d.tap("REC"); feed(d, 1990); d.tap("REC"); d.wait(500);
    d.key("G4"); d.wait(300); d.shot("sampling/where");
    d.turn("K2", 4); d.wait(300); d.tap("SAVE"); d.wait(900); d.tap("SAVE"); d.wait(900);
    d.tap("HOME"); settle(d); d.tap("SEQ"); d.wait(300);
    for (const n of ["F3", "C4"]) d.key(n);
    d.key("F#3"); for (const n of ["A3", "E4"]) d.key(n);
    settle(d); d.shot("sampling/second");
  },
  async recording() {
    const d = await unit();
    d.turn("ALGO", 4); d.tap("PLAY"); d.wait(600); d.tap("REC");
    for (const n of ["E5", "D5", "C5", "A4"]) { d.key(n, 120); d.wait(90); }
    d.tap("REC"); settle(d);
    d.hold("OCTDN"); d.tap("REC"); d.free("OCTDN"); d.wait(300); settle(d); d.shot("recording/rec-layer");
    d.turn("K1", 1); d.wait(300); d.shot("recording/click");
    d.turn("K2", 1); d.wait(300); d.shot("recording/count-in");
    d.turn("K4", 1); d.wait(300); d.shot("recording/feel");
    ex_hold(d, "F3", 1500); d.shot("recording/clear");
  },
  async settings() {
    const d = await unit();
    d.hold("HOME"); d.wait(800); d.free("HOME"); d.wait(300);
    d.turn("K1", 3); d.wait(300); d.shot("settings/theme");
    d.tap("HOME"); d.tap("HOME"); d.tap("PLAY"); d.wait(900); settle(d); d.shot("settings/every-screen");
  },
  async steps() {
    const d = await unit();
    bass(d);
    d.turn("PRESETS", 4); d.wait(200);
    d.hold("OCTDN"); d.wait(900); d.turn("K2", -3); d.wait(200); d.shot("steps/skipp-size");
    d.free("OCTDN"); d.turn("K2", 1); settle(d); d.shot("steps/skipp-fine"); d.turn("PRESETS", -4); d.wait(200); d.hold("OCTDN"); d.wait(500); d.turn("PRESETS", 15); d.tap("ENV"); d.wait(100); d.shot("steps/clear");
  },
  async pages() {
    const d = await unit();
    bass(d); d.tap("HOME"); d.tap("PLAY"); d.wait(900);
    d.hold("SEQ"); d.wait(700); d.key("G3"); d.key("B3"); d.wait(100); d.shot("variation/tools"); d.free("SEQ"); settle(d);
    d.hold("SEQ"); d.wait(700); d.key("C4"); d.wait(200); d.turn("K1", 1); d.turn("K3", 2); d.wait(200); d.shot("variation/euclid"); d.tap("OCTDN"); d.free("SEQ"); settle(d);
    d.tap("FX"); d.wait(3000); d.turn("K3", 45); settle(d); d.shot("track-fx/fx");
    d.tap("FX"); d.turn("K1", 50); settle(d); d.shot("track-fx/drive");
  },
  async keys() {
    const d = await unit();
    d.turn("ALGO", 4); d.tap("OCTDN"); d.tap("SEL"); d.turn("K2", 2); settle(d); d.shot("keys/scale");
    d.hold("SEL"); d.wait(700); d.key("A3"); d.wait(200); d.shot("keys/root"); d.free("SEL"); settle(d);
    d.turn("K3", 2); settle(d); d.shot("keys/quantize");
    d.tap("SEL"); d.turn("K1", 1); d.key("C4"); settle(d); d.shot("keys/chord");
    d.turn("K2", 1); d.key("C4"); settle(d); d.shot("keys/voicing"); d.turn("K2", -1);
    d.turn("SELECT", -1); d.turn("K3", 1); settle(d); d.shot("keys/solo");
    d.turn("K3", 1); settle(d); d.shot("keys/skipp-chord");
    d.turn("K3", -4); d.turn("K4", 2); settle(d); d.shot("keys/skipp-lead");
    d.turn("SELECT", 2); settle(d); d.shot("keys/skipp-tracks");
    d.turn("SELECT", -1); d.turn("K4", 1); settle(d); d.shot("keys/skipp-steps");
  },
  async euclid() {
    const d = await unit();
    d.turn("ALGO", 3); d.tap("SEQ"); d.turn("SELECT", 3); d.wait(300);
    const lane = (hits, steps, turn) => { d.turn("K2", steps); d.turn("K1", hits); d.turn("K3", turn); d.turn("K4", 1); d.wait(200); };
    lane(4, 0, 0); lane(2, 0, 4); lane(3, -11, 0); lane(9, 0, 0); d.turn("K4", -2); d.tap("PLAY"); d.wait(3000); d.shot("variation/skipp-euclid");
  },
  async chords() {
    const d = await unit();
    d.turn("ALGO", 1); d.tap("SEQ"); d.wait(300);
    d.tap("REC"); d.key("A3", 200); d.tap("REC"); d.turn("PRESETS", -1); settle(d);
    for (const n of ["C4", "E4", "G4"]) { d.hold("OCTDN"); d.key(n); d.wait(100); if (n === "G4") d.shot("steps/chord-key"); d.free("OCTDN"); d.wait(200); }
    d.turn("K3", 3); settle(d);
    d.hold("OCTDN"); d.turn("K2", -3); d.turn("K3", -3); d.free("OCTDN"); settle(d);
    d.key("E4"); d.turn("K2", 2); d.turn("K3", 4); d.wait(200); d.shot("steps/chord-note"); settle(d);
    d.turn("SELECT", 2); d.turn("PRESETS", 5); settle(d); d.shot("variation/skipp-direction");
    d.tap("LFO"); d.turn("SELECT", 2); settle(d); d.turn("K1", 7); d.turn("K2", 1); d.turn("K3", 40); d.turn("K4", 8); d.wait(300); d.shot("variation/skipp-mod-dir");
  },
};
for (const [name, run] of Object.entries(chapters)) if (!only || only === name) await run();
