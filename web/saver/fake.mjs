// SPDX-License-Identifier: GPL-3.0-only
// A simulated FM-1 for the Save page's tests: firmware that takes an updater as Skiff's ota.c or M-VAVE's does, then the
// helper as m-bootloader's docs/SPEC.md 11.6 and 11.7 describe it (reads, checksum, the two-pass install).
import { crc16, crc32, enc } from "./lib/formats.js";
import { pack7, unpack7 } from "./lib/protocol.js";
const u32 = (b, a) => (b[a] | b[a + 1] << 8 | b[a + 2] << 16 | b[a + 3] << 24) >>> 0, u16 = (b, a) => b[a] | b[a + 1] << 8;
const le = (v, n) => Array.from({ length: n }, (_, i) => (v / 2 ** (8 * i)) & 0xff);
export class FakeFm1 {
  constructor(flash, identity) {
    this.flash = flash; this.firmware = identity; this.stage = false; this.dead = false; this.sent = 0; this.dieAfterSectors = 0;
    this.input = { name: "FM-1", state: "connected", onmidimessage: null };
    this.output = { name: "FM-1", state: "connected", send: (b) => { if (!this.dead) queueMicrotask(() => this.got(Uint8Array.from(b))); } };
  }
  startStage() { this.stage = true; this.job = null; }
  revive() { this.dead = false; this.dieAfterSectors = 0; this.job = null; }
  bootable() { return !this.flash.subarray(0x4000, 0x5000).every((b) => b === 0xff); }
  tell(cmd, body) {
    let s = 0; for (const b of body) s += b;
    const m = Uint8Array.from([0xf0, ...pack7([0, 0x59, cmd, ...le(body.length, 3), ...body, ~s & 0xff]), 0xf7]);
    if (!this.dead) setTimeout(() => this.input.onmidimessage?.({ data: m }), 0);
  }
  ask(addr, len) { return new Promise((r) => { this.waiting = { addr, len, r }; this.tell(0x30, [0, ...le(addr, 4), ...le(len, 3)]); }); }
  got(b) {
    if (b[1] === 0x22 && b[2] === 0x24 && b[3] === 0x35) {
      if (b[4] === 0x7f) (this.stage ? this.install() : this.update()).catch((e) => { if (e !== "dead") throw e; });
      if (b[4] === 0x7e && this.stage) this.reboot(false);
      return;
    }
    const d = unpack7(b.subarray(1, -1)), n = d[3] | d[4] << 8 | d[5] << 16, body = d.subarray(6, 6 + n);
    if (d[2] === 0x30 && this.waiting && u32(body, 1) === this.waiting.addr) { const w = this.waiting; this.waiting = null; w.r(body.slice(8)); return; }
    if (d[2] === 0x11) return this.tell(0x11, [...new TextEncoder().encode((this.stage ? "ota-FM-1_900" : this.firmware).padEnd(27, "\0"))]);
    if (!this.stage) return;
    const at = u32(body, 1), c = body[5] | body[6] << 8 | body[7] << 16;
    if (d[2] === 0x12) this.tell(0x12, [...new TextEncoder().encode("MBOOT"), 1, 2, 1, ...le(0x980f, 2), ...le(0x100000, 4), ...le(0x856014, 4), 1, 2, 3, 4, 5, 6, 7, 8, 0, 0, ...new TextEncoder().encode("3.1-fake\0")]);
    else if (d[2] === 0x23 && c <= 512 && at + c <= 0x100000) this.tell(0x23, [...body, ...this.flash.subarray(at, at + c)]);
    else if (d[2] === 0x24) this.tell(0x24, [...body, ...le(crc32(this.flash.subarray(at, at + c)), 4)]);
    else this.tell(0, [1]);
  }
  async entries() {
    const h = await this.ask(0, 512), h2 = await this.ask(512, 512), all = Uint8Array.from([...h, ...h2]), head = enc(all.subarray(0, 64), 0xffff);
    if (crc16(head.subarray(2)) !== u16(head, 0)) return null;
    return Array.from({ length: u16(head, 8) }, (_, i) => enc(all.subarray(64 + i * 80, 144 + i * 80), 0xffff)).map((e) => ({ type: u16(e, 0), crc: u16(e, 4), off: u32(e, 8), len: u32(e, 12) }));
  }
  async update() {                                    // the firmware's own updater, up to the restart
    const list = await this.entries(), fl = list?.find((e) => e.type === 0), ota = list?.find((e) => e.type === 100);
    const skiff = Number(/_(\d+)$/.exec(this.firmware)[1]) >= 200;
    if (!ota || (skiff ? fl?.len !== 0x93000 : fl)) return;             // refused: silence, as they do
    const got = [];
    for (let a = 0; a < ota.len; a += 512) got.push(...await this.ask(ota.off + a, Math.min(512, ota.len - a)));
    this.flash.fill(0xff, 0xe0000, 0xe5000); this.flash.set(got, 0xe0000);
    await this.ask(0xe0000000, 8);
    this.reboot(true);
  }
  reboot(stage) { this.stage = stage; this.onreboot?.(); }
  async install() {
    const fl = (await this.entries())?.find((e) => e.type === 0);
    if (!fl || fl.len % 4096 || fl.len <= 0x4000 || fl.len > 0xff000) return;
    const read = async (a) => { const o = []; for (let i = 0; i < 4096; i += 512) o.push(...await this.ask(fl.off + a + i, 512)); return Uint8Array.from(o); };
    let c = 0; for (let a = 0; a < fl.len; a += 4096) c = crc16(await read(a), c);
    if (c !== fl.crc) return;
    this.flash.fill(0xff, 0x4000, 0x5000);
    let n = 0;
    for (const a of [...Array.from({ length: fl.len / 4096 - 5 }, (_, i) => 0x5000 + i * 4096), 0x4000]) {
      if (this.dieAfterSectors && ++n > this.dieAfterSectors) { this.dead = true; return; }
      this.flash.set(await read(a), a);
    }
    await this.ask(0xf0000000, 8);
    this.reboot(false);
  }
}
