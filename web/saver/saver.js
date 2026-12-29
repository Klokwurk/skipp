// SPDX-License-Identifier: GPL-3.0-only
// Save the whole FM-1, whatever firmware it runs, and put such a file back. The browser can't read the flash through
// most firmware, so the page starts a helper in the FM-1's memory (lib/helper.js) and reads through that.
import { AppStatus, crc32 } from "./lib/formats.js";
import { FINISH, Link, Unit, UnitLost, findPorts, portNames } from "./lib/protocol.js";
import { kindsFor, loadHelper } from "./lib/helper.js";
import { fileName, firmwareName, imageOf, isFm1, planPutBack, session } from "./lib/core.js";

const $ = (id) => document.getElementById(id);
const S = { link: null, unit: null, identity: null, was: null, info: null, flash: null, unitState: null, saved: null, plan: null, image: null, started: false, busy: false };

const log = (t) => { $("log").textContent += `${new Date().toLocaleTimeString()} ${t}\n`; };
function say(text, kind = "") { $("status").textContent = text; $("status").className = kind; if (text) log(text); }
function bar(done, total) { $("bar").hidden = total === undefined; if (total !== undefined) { $("bar").max = total; $("bar").value = Math.min(done, total); } }

const other = "If it has m-bootloader, hold PLAY while switching it on, choose MIDI MODE and try again. Otherwise use M-Flasher, a free program for Windows, macOS and Linux (link below).";

// ---- the cable ----

function drop() { if (S.link) S.link.close(); S.link = S.unit = null; }
// asked for afresh each time: Chrome on macOS doesn't add a unit that restarts to a list it gave before
const midi = () => navigator.requestMIDIAccess({ sysex: true });

async function probe(port) {
  const link = new Link(port.input, port.output);
  try {
    const unit = new Unit(link), identity = await unit.identity(800, 1);
    return { identity, info: identity ? await unit.info(600) : null };
  } catch { return { identity: null, info: null }; } finally { link.close(); }
}

async function use(port, { identity, info }) {
  drop();
  S.link = new Link(port.input, port.output);
  S.unit = new Unit(S.link);
  S.identity = identity; S.info = info;
  if (!identity.startsWith("ota-")) S.was = identity;
  log(`${port.name}: ${identity}${info ? `, ${info.kind} ${info.version}` : ""}`);
}

async function connect() {
  say("Looking for the FM-1");
  let access;
  try { access = await midi(); } catch { throw new Error("The browser didn't allow MIDI. Allow it for this site (the icon in the address bar) and try again."); }
  const seen = [];
  // ports named like an FM-1 first; other gear is asked who it is only when there are none
  const named = findPorts(access);
  for (const port of named.length ? named : findPorts(access, { any: true })) {
    const p = await probe(port);
    if (!p.identity) continue;
    if (isFm1(p.identity)) return use(port, p);
    seen.push(p.identity);
  }
  if (seen.length) throw new Error(`This page is for the FM-1. The connected unit says it is ${seen[0]}.`);
  const names = portNames(access);
  throw new Error(`No FM-1 found. Check that it is on and the cable carries data, close other pages and apps that use it, wait half a minute and try again.${names.length ? ` MIDI devices seen: ${names.join(", ")}.` : ""}`);
}

async function waitFor(seconds, wanted) {
  drop();
  const end = Date.now() + seconds * 1000;
  while (Date.now() < end) {
    await new Promise((r) => setTimeout(r, 1000));
    let access;
    try { access = await midi(); } catch { continue; }
    const named = findPorts(access);
    for (const port of named.length ? named : findPorts(access, { any: true })) {
      const p = await probe(port);
      if (p.identity && isFm1(p.identity) && wanted(p)) { await use(port, p); return true; }
    }
  }
  return false;
}

// ---- the helper, and reading ----

async function startHelper() {
  if (S.identity.startsWith("ota-")) throw new Error("This FM-1 is waiting for an update to finish. Finish it with the installer it was started from, then come back.");
  say("Starting the helper. The FM-1 will restart");
  let ok = false;
  for (const kind of kindsFor(S.identity)) {
    const { image, end } = await loadHelper(kind);
    log(`helper (${kind})`);
    try {
      await S.unit.serveUpdate(image, { finish: FINISH.APP, idleMs: 8000, onProgress: (at) => bar(at, end) });
      ok = true; break;
    } catch (e) {
      if (!(e instanceof UnitLost)) throw e;
      log(e.message);
      if (S.link.lost || !(await S.unit.identity(800, 1).catch(() => null))) { ok = true; break; }   // gone, not refusing: it restarted
    }
  }
  if (!ok) throw new Error(`${S.identity} didn't accept the helper. Nothing was changed, and it keeps running. ${other}`);
  S.started = true;
  bar(0, 1);
  if (!(await waitFor(45, (p) => p.info))) throw new Error("The helper didn't appear. Switch the FM-1 off and on: its firmware starts again. Then try once more.");
}

/** Connected, helper running, and the whole flash read and checked. */
async function ready() {
  if (S.flash && S.unit && !S.link.lost && await S.unit.info(1500).catch(() => null)) return;
  S.flash = S.saved = null;
  drop();
  await connect();
  if (!S.info) await startHelper();
  const t0 = Date.now(), n = S.info.capacity;
  if (n !== 0x100000) throw new Error(`This FM-1's memory is ${n} bytes, not the 1 MB this page knows.`);
  say("Reading the FM-1");
  const flash = await S.unit.readAll(n, (at) => {
    bar(at, n);
    const left = Math.ceil((Date.now() - t0) / at * (n - at) / 1000);
    if (at > 32768) $("status").textContent = `Reading the FM-1: ${Math.floor(at * 100 / n)}%, about ${left} s left`;
  });
  say("Checking the copy");
  if (await S.unit.check(0, n) !== crc32(flash)) throw new Error("The copy doesn't match the FM-1's own checksum. Try again.");
  log(`read in ${Math.round((Date.now() - t0) / 1000)} s, checksum matches`);
  S.flash = flash;
  S.unitState = session(flash, S.info, S.identity);
}

function download() {
  const name = S.saved || fileName(S.unitState.analysis, S.was, new Date());
  const url = URL.createObjectURL(new Blob([S.flash], { type: "application/octet-stream" }));
  const a = document.createElement("a");
  a.href = url; a.download = name;
  document.body.append(a); a.click(); a.remove();
  setTimeout(() => URL.revokeObjectURL(url), 60000);
  S.saved = name;
  log(`saved ${name}`);
}

// ---- what the buttons do ----

async function run(what) {
  if (S.busy) return;
  S.busy = true; show();
  const guard = (e) => { e.preventDefault(); e.returnValue = ""; };
  addEventListener("beforeunload", guard);
  let lock = null;
  try {
    lock = await navigator.wakeLock?.request("screen").catch(() => null);
    await what();
  } catch (e) {
    log(String(e.stack || e));
    say(e instanceof UnitLost ? `The connection to the FM-1 was lost. ${S.image ? "Leave it switched on and carry on above." : "Switch it off and on, and try again."}` : e.message, "bad");
  } finally {
    removeEventListener("beforeunload", guard);
    lock?.release?.().catch(() => {});
    bar(); S.busy = false; show();
  }
}

const save = () => run(async () => {
  await ready();
  download();
  const a = S.unitState.analysis;
  say(`Saved ${firmwareName(a, S.was)} as ${S.saved}.`, "good");
  if (a.appStatus !== AppStatus.OK) log(`firmware state: ${a.appStatusText}`);
  $("hurt").hidden = a.appStatus === AppStatus.OK;
});

const restart = () => run(async () => {
  try { S.unit.restart(); } catch { /* gone already */ }
  drop(); S.flash = S.info = S.plan = null; S.started = false;
  say("The FM-1 is starting its own firmware again.", "good");
});

const choose = () => run(async () => {
  const file = $("file").files[0];
  if (!file) return;
  S.plan = null;
  const data = new Uint8Array(await file.arrayBuffer());
  await ready();
  const plan = await planPutBack(S.unitState, data);
  if (!plan.sectors.length) { say("This FM-1 already holds exactly what is in that file.", "good"); return; }
  if (!S.saved) download();                                    // the way back from the way back
  S.plan = plan;
  const incoming = session(data, S.info, S.identity).analysis;
  $("plan").textContent = `${file.name} holds ${firmwareName(incoming, null)}. It replaces the firmware, music, sounds, samples and settings on this FM-1, which now has ${firmwareName(S.unitState.analysis, S.was)}.`;
  $("plan-saved").textContent = `What is on it now was saved first, as ${S.saved}. Check that the file is in your downloads.`;
  $("sure").checked = false;
  say("");
});

const write = () => run(async () => {
  if (S.plan) { S.image = imageOf(S.plan); S.plan = null; }
  if (!S.unit || S.link.lost) {
    say("Looking for the FM-1");
    if (!(await waitFor(20, (p) => p.info))) throw new Error("The FM-1 isn't answering. Leave it switched on, plug the cable back in and press Carry on.");
  }
  const image = S.image;
  let writing = false, last = 0;
  say("The FM-1 is checking the file. Nothing is erased yet");
  await S.unit.serveUpdate(image, {
    finish: FINISH.LOADER, idleMs: 60000,
    onProgress: (at) => {                                      // it reads the file once to check it, then again to write it
      if (!writing && last >= image.length - 0x400 && at < last) { writing = true; say("Writing. Keep the FM-1 on and plugged in"); }
      last = at;
      bar(at, image.length);
    },
  });
  S.image = S.flash = S.saved = null; S.started = false;
  bar(0, 1); say("Written. The FM-1 is restarting");
  const back = await waitFor(60, (p) => !p.info);
  say(back ? `Done. The FM-1 is back and says it runs ${S.identity}.` : "Written and checked, but the FM-1 hasn't come back on USB. Switch it off and on, and see that it starts.", back ? "good" : "");
  drop(); S.info = null;
  $("file").value = "";
});

function show() {
  const on = !!S.info && !!S.flash;
  $("save").disabled = $("file").disabled = S.busy || !!S.image;
  $("save").textContent = on && S.saved ? "Save it again" : "Save this FM-1";
  $("after").hidden = !on || S.busy || !!S.image;
  $("confirm").hidden = !S.plan || S.busy;
  $("write").disabled = !$("sure").checked;
  $("again").hidden = !S.image || S.busy;
}

$("save").addEventListener("click", save);
$("restart").addEventListener("click", restart);
$("file").addEventListener("change", choose);
$("sure").addEventListener("change", show);
$("write").addEventListener("click", write);
$("carry").addEventListener("click", write);
$("cancel").addEventListener("click", () => { S.plan = null; $("file").value = ""; say("Nothing was written."); show(); });
if (navigator.requestMIDIAccess) show();
else { $("save").disabled = $("file").disabled = true; say("This browser can't reach the FM-1. Open the page in Chrome or Edge.", "bad"); }
