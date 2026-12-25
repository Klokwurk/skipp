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
const settle = (d) => d.wait(1600);                   // a footer message gone

const chapters = {
  async song() {
    const d = await unit();
    bass(d); d.tap("HOME"); d.tap("PLAY"); d.wait(900);
    d.hold("ARP"); d.wait(400); d.shot("song/loop");
    d.key("G3"); d.wait(150); d.shot("song/vary");
    d.free("ARP"); d.tap("SEQ"); d.turn("PRESETS", 4); d.turn("K1", 5); d.turn("PRESETS", 7); d.turn("K1", -3); settle(d);
    d.shot("song/change");
    d.hold("ARP"); d.wait(300); d.key("A3"); d.wait(200); d.shot("song/more");
    settle(d); d.key("F3"); d.wait(150); d.shot("song/switch");
    d.free("ARP"); d.wait(2500);
    d.turn("SELECT", 4); d.wait(300); settle(d); d.shot("song/page");
    d.turn("K1", 1); d.wait(300); d.hold("HOME"); d.wait(500); d.tap("OCTUP"); d.free("HOME"); d.wait(200); d.shot("song/new");
    settle(d);
    d.turn("K4", 1); d.wait(250); d.shot("song/launch"); d.turn("K4", -1);
    d.turn("K1", -1); settle(d); d.turn("K3", 1); d.wait(250); d.shot("song/join");
    d.turn("K3", -1); settle(d);
    d.turn("K1", 1); d.wait(300); d.hold("HOME"); d.wait(500); d.tap("EDIT"); d.free("HOME"); d.wait(200); d.shot("song/delete"); settle(d);
    d.tap("PLAY"); d.wait(3500); d.tap("SAVE"); d.turn("SELECT", 1); settle(d); d.shot("song/kept");
  },
  async sampling() {
    const d = await unit();
    d.turn("ALGO", 4); d.wait(300); d.shot("sampling/track");
    d.hold("HOME"); d.tap("OCTUP"); d.free("HOME"); d.wait(300);
    d.ex.shoot_usb(1); d.wait(300); d.shot("sampling/recorder");
    d.tap("REC"); feed(d, 900); d.shot("sampling/record");
    feed(d, 1090); d.tap("REC"); d.wait(500);
   
    d.turn("K3", 30); d.turn("K4", -30); d.wait(300); d.shot("sampling/trim");
    d.tap("SAVE"); d.wait(600); d.shot("sampling/save");
    settle(d); d.tap("EDIT"); d.turn("SELECT", 1); settle(d);
    d.turn("K2", 24); d.turn("K4", -16); settle(d); d.shot("sampling/tone");
    d.tap("HOME"); d.hold("HOME"); d.wait(800); d.free("HOME"); d.wait(300);
    d.turn("ALGO", 2); d.wait(200); d.turn("PRESETS", 1); d.wait(300);
    const img = fs.readFileSync(imgPath);
    new Uint8Array(d.ex.memory.buffer, d.ex.shoot_drive(), img.length).set(img);
    d.tap("OCTUP"); d.tap("OCTUP"); d.wait(300); d.shot("sampling/drive");
    d.tap("HOME"); d.wait(300); d.hold("HOME"); d.tap("OCTUP"); d.free("HOME"); d.wait(300);
    d.ex.shoot_plug(1); d.wait(500); d.shot("sampling/files");
    d.turn("PRESETS", 1); d.wait(200);
    d.tap("PLAY"); d.wait(1500); d.shot("sampling/loaded");
  },
  async settings() {
    const d = await unit();
    d.hold("HOME"); d.wait(800); d.free("HOME"); d.wait(300);
    d.turn("K1", 3); d.wait(300); d.shot("settings/theme");
    d.turn("K1", 1); d.wait(300); d.tap("HOME"); d.tap("HOME"); d.tap("PLAY"); d.wait(900); settle(d); d.shot("settings/every-screen");
  },
  async steps() {
    const d = await unit();
    bass(d);
    d.turn("PRESETS", 4); d.wait(200);
    d.hold("HOME"); d.wait(500); d.turn("K2", -3); d.wait(200); d.shot("steps/skipp-size");
    d.free("HOME"); d.turn("K2", 1); settle(d); d.shot("steps/skipp-fine");
  },
};
for (const [name, run] of Object.entries(chapters)) if (!only || only === name) await run();
