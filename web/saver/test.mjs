// SPDX-License-Identifier: GPL-3.0-only
// node web/saver/test.mjs PACKAGE.fwsc [FLASH_DUMP.bin]: the Save page's parts against a simulated FM-1.
// FLASH_DUMP.bin: a real FM-1's flash, such as github.com/jvitkauskas/fm1-backup's (not in this repository).
import assert from "node:assert/strict";
import { readFileSync, writeFileSync, mkdtempSync } from "node:fs";
import { execFileSync } from "node:child_process";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { Link, Unit, FINISH, UnitLost } from "./lib/protocol.js";
import { kindsFor, loadHelper } from "./lib/helper.js";
import { fileName, imageOf, isFm1, planPutBack, session } from "./lib/core.js";
import { crc16, crc32, packageFlash, parsePackage } from "./lib/formats.js";
import { FakeFm1 } from "./fake.mjs";

let n = 0;
const ok = (name) => { n++; console.log(`ok ${name}`); };
const here = new URL(".", import.meta.url);
const get = async (f) => new Uint8Array(readFileSync(new URL(`assets/${f}`, here)));
const pkg = parsePackage(new Uint8Array(readFileSync(process.argv[2])));

for (const id of ["FM-1_015", "FM-1_726", "Melodee FM-1_91061", "ota-FM-1_900", "MiniFM_016", "FM-1+VA_102"]) assert(isFm1(id), id);
for (const id of ["SMK-37 Pro_016", "ota-SMK-37 Pro_900", "", null]) assert(!isFm1(id), id);
ok("an FM-1 is told from an SMK-37 by its identity");
assert.equal(kindsFor("FM-1_726")[0], "sized"); assert.equal(kindsFor("FM-1_016")[0], "plain");

// Skiff's and Skipp's own updater, compiled for this computer
const dir = mkdtempSync(join(tmpdir(), "saver-")), exe = join(dir, "t");
execFileSync(process.env.CC || "cc", ["-w", "-o", exe, new URL("../../tests/saver_ota_test.c", here).pathname]);
for (const [kind, want] of [["sized", "take"], ["listed", "refuse"], ["plain", "refuse"]]) {
  const h = await loadHelper(kind, get), f = join(dir, kind);
  writeFileSync(f, h.image);
  console.log("  ", kind, execFileSync(exe, [f, String(h.end), want]).toString().trim());
  ok(`this firmware's updater ${want}s the ${kind} helper`);
}

// a unit running Skipp: the package's flash image on a real (or made up) flash
const flash = process.argv[3] ? new Uint8Array(readFileSync(process.argv[3])) : (() => {
  const f = new Uint8Array(0x100000).map((_, i) => (i >= 0x93000 && i < 0xfc000 ? (i * 7) & 0xff : 0xff));
  f.set(packageFlash(pkg).subarray(0, 0x4000)); return f; })();
const stock = flash.slice();
flash.set(packageFlash(pkg).subarray(0x4000), 0x4000);
for (let i = 0x97000; i < 0xa0000; i++) flash[i] = (i * 13) & 0xff;                // music
const link = (d) => new Unit(new Link(d.input, d.output));

const dev = new FakeFm1(flash.slice(), "FM-1_726");
let u = link(dev);
assert.equal(await u.identity(), "FM-1_726"); assert.equal(await u.info(50), null);
let took = null;
for (const kind of kindsFor("FM-1_726")) {
  const h = await loadHelper(kind, get);
  try { await u.serveUpdate(h.image, { finish: FINISH.APP, idleMs: 1200 }); took = kind; break; } catch (e) { assert(e instanceof UnitLost); }
}
assert.equal(took, "sized");
u = link(dev);
const info = await u.info();
assert.equal(info.kind, "stage");
const copy = await u.readAll(info.capacity);
assert.equal(await u.check(0, info.capacity), crc32(copy));
assert.deepEqual(copy, dev.flash);
ok("the helper starts and the whole flash is read, checksum matching");
let differ = 0;
for (let i = 0; i < copy.length; i++) if (copy[i] !== flash[i]) { assert(i >= 0xe0000 && i < 0xe5000); differ++; }
ok(`the copy is the flash as it was, but for the update area (${differ} bytes)`);

const s = session(copy, info, "ota-FM-1_900");
console.log("   file:", fileName(s.analysis, "FM-1_726", new Date(2026, 11, 29, 9, 5, 7)), "|", s.analysis.appStatusText);
assert.equal(s.analysis.appStatus, "OK");
assert.match(fileName(s.analysis, "FM-1_726", new Date()), /^FM-1-image-(Skipp|Skiff)-\d/);

// the unit gets another firmware and other data; the file goes back
if (process.argv[3]) {
  const other = session(stock.slice(), info, "ota-FM-1_900");
  console.log("   stock:", other.analysis.firmwareText);
  const plan = await planPutBack(other, copy);
  const d2 = new FakeFm1(stock.slice(), "FM-1_015"); d2.startStage();
  await link(d2).serveUpdate(imageOf(plan), { finish: FINISH.LOADER });
  assert.deepEqual(d2.flash, copy);
  ok("put back over other firmware: every byte is the saved one's");
  const d3 = new FakeFm1(stock.slice(), "FM-1_015"); d3.startStage(); d3.dieAfterSectors = 20;
  await assert.rejects(link(d3).serveUpdate(imageOf(plan), { finish: FINISH.LOADER, idleMs: 1200 }), UnitLost);
  assert(!d3.bootable());
  d3.revive();
  const half = session(d3.flash.slice(), info, "ota-FM-1_900");
  assert.equal(half.analysis.board.key, "fm1");
  await link(d3).serveUpdate(imageOf(await planPutBack(half, copy)), { finish: FINISH.LOADER });
  assert.deepEqual(d3.flash, copy);
  ok("cut off in the middle: carried on, also from a page opened again");
}
const refusal = async (data, re, name) => { await assert.rejects(planPutBack(s, data), re); ok(name); };
await refusal(copy.slice(0, 5000), /not an FM-1 image/, "refused: a file that is not an image");
const bad = copy.slice(); bad[0x9000] ^= 1;
await refusal(bad, /damaged/, "refused: damaged firmware");
const boot = copy.slice(); boot[0x3000] ^= 1;
await refusal(boot, /start-up part/, "refused: another start-up part");
assert.equal((await planPutBack(s, copy.slice())).sectors.length, 0);
ok("the same content: nothing to write");
console.log(`${n} checks passed`);
