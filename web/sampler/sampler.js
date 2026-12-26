// SPDX-License-Identifier: GPL-3.0-only
// Skipp's phone sampler: record from the phone's microphone or a plugged-in one, trim, and keep the sounds in the
// browser's own storage (IndexedDB), with nothing plugged in and no connection. A sound is
//   { id, name, made: ms, raw: Float32Array at SMP.RATE, a, b, env }     (raw stays whole: a trim can always be undone;
//   env: its envelope, samples.js shapeSound, put on only as the sound is played, shared or sent)
// Every change is stored at once, a new recording as soon as it stops, so closing the page loses nothing.
// With an FM-1 on the cable (Web MIDI) it fills the slots USR1..3 and swaps the tracks' presets. Shared with the editor:
// ../protocol.js, ../samples.js, ../themes.js.
"use strict";
{
  const MAX_S = 60, SLOT_S = SMP.MAX_DATA * 2 / SMP.RATE;                 // the longest recording; what one FM-1 slot holds
  const $ = (id) => document.getElementById(id);
  const say = (text = "") => { $("say").textContent = text; };
  const secs = (n, d = 2) => `${(n / SMP.RATE).toFixed(d)} s`;

  /* ---- the sounds on the phone ---- */
  const open = new Promise((res, rej) => {
    const r = indexedDB.open("skipp-sampler", 1);
    r.onupgradeneeded = () => r.result.createObjectStore("sounds", { keyPath: "id" });
    r.onsuccess = () => res(r.result);
    r.onerror = () => rej(r.error);
  });
  async function store(mode, fn) {
    const tx = (await open).transaction("sounds", mode), q = fn(tx.objectStore("sounds"));
    return new Promise((res, rej) => { tx.oncomplete = () => res(q.result); tx.onerror = tx.onabort = () => rej(tx.error); });
  }
  const keepFailed = (e) => say(e && e.name === "QuotaExceededError" ? "The phone is out of space, so this sound isn't kept." : "This browser couldn't keep the sound. Share it as a WAV instead.");
  const put = (s) => store("readwrite", (o) => o.put(s));
  let sounds = [], cur = null, fresh = false;                             // cur: the sound on the Trim screen; fresh: just recorded

  /* ---- screens ---- */
  function show(v) {
    if (rec && v !== "record") return;
    for (const x of ["record", "trim", "slice", "shape", "sounds", "send", "library"]) $("v-" + x).hidden = x !== v;
    for (const b of document.querySelectorAll("nav button")) {
      if (b.dataset.v === (["trim", "slice", "shape"].includes(v) ? (fresh ? "record" : "sounds") : v)) b.setAttribute("aria-current", "page");
      else b.removeAttribute("aria-current");
    }
    hush();
    if (v === "sounds") list();
    if (v === "trim") trimShow();
    if (v === "slice") sliceShow();
    if (v === "shape") shapeShow();
    if (v === "send") sendShow();
    if (v === "library") libShow();
  }

  /* a sound as it leaves the phone: cut, faded at the cuts, shaped */
  const render = (s) => shapeSound(cutFade(s.raw, s.a, s.b), s.env);

  /* ---- listening ---- */
  let ctx = null, src = null, onEnd = null;
  function hush() {
    if (src) { src.onended = null; try { src.stop(); } catch (e) { /* already ended */ } src = null; }
    if (onEnd) { onEnd(); onEnd = null; }
  }
  function hear(s, ended) {
    hush();
    ctx = ctx || new AudioContext();
    ctx.resume().catch(() => {});
    const x = normalize(render(s)), buf = ctx.createBuffer(1, x.length, SMP.RATE), d = buf.getChannelData(0);
    for (let i = 0; i < x.length; i++) d[i] = x[i] / 32768;
    src = ctx.createBufferSource();
    src.buffer = buf;
    src.connect(ctx.destination);
    src.onended = hush;
    onEnd = ended;
    src.start();
  }

  /* ---- recording ---- */
  let rec = null, starting = false;                                       // rec: { ctx, stream, chunks, n, max, peak, lock }
  const lvl = $("lvl");
  lvl.append(...Array.from({ length: 24 }, (_, i) => { const e = document.createElement("i"); if (i > 21) e.className = "top"; else if (i > 16) e.className = "hi"; return e; }));
  const level = (p) => [...lvl.children].forEach((e, i) => e.classList.toggle("on", p > 0 && (20 * Math.log10(p) + 48) / 2 > i));   // 2 dB a bar, from -48
  const HINT = `Up to ${MAX_S} seconds. One FM-1 slot holds about ${Math.floor(SLOT_S)}.`;
  $("hint").textContent = HINT;

  async function mics() {
    let all = [];
    try { all = (await navigator.mediaDevices.enumerateDevices()).filter((d) => d.kind === "audioinput"); } catch (e) { /* none */ }
    const want = $("mic").value || localStorage.getItem("skipp-mic") || "";
    $("mic").replaceChildren(new Option("Phone's choice", ""), ...all.filter((d) => d.deviceId && d.deviceId !== "default" && d.label).map((d) => new Option(d.label, d.deviceId)));
    $("mic").value = all.some((d) => d.deviceId === want) ? want : "";
  }
  async function start() {
    if (rec || starting) return;
    starting = true;
    hush();
    say();
    let stream = null, c = null;
    try {
      if (!navigator.mediaDevices) throw new Error("no microphone here");
      const id = $("mic").value;
      stream = await navigator.mediaDevices.getUserMedia({ audio: { deviceId: id ? { exact: id } : undefined,
        echoCancellation: false, noiseSuppression: false, autoGainControl: false } });
      c = new AudioContext();
      await c.resume();
      const url = URL.createObjectURL(new Blob([REC_WORKLET], { type: "text/javascript" }));
      try { await c.audioWorklet.addModule(url); } finally { URL.revokeObjectURL(url); }
      const node = new AudioWorkletNode(c, "felucca-rec"), mute = c.createGain();
      mute.gain.value = 0;                                                // pulled by the graph, but nothing is heard
      c.createMediaStreamSource(stream).connect(node).connect(mute).connect(c.destination);
      const r = rec = { ctx: c, stream, chunks: [], n: 0, max: MAX_S * c.sampleRate, peak: 0, lock: null };
      node.port.onmessage = (e) => {
        if (rec !== r) return;
        const x = e.data.subarray(0, Math.max(0, r.max - r.n));
        r.chunks.push(x);
        r.n += x.length;
        for (const v of x) r.peak = Math.max(r.peak, Math.abs(v));
        if (r.n >= r.max) stop();
      };
      const track = stream.getAudioTracks()[0];
      track.onended = () => { if (rec === r) stop("The microphone was unplugged. What it recorded is kept."); };
      if (navigator.wakeLock) navigator.wakeLock.request("screen").then((l) => { if (rec === r) r.lock = l; else l.release(); }, () => {});
      $("rec").classList.add("on");
      $("rec").setAttribute("aria-label", "Stop");
      $("mic").disabled = true;
      $("hint").textContent = `Tap to stop. Recording from ${track.label || "the microphone"}.`;
      requestAnimationFrame(tick);
      await mics();                                                       // (the names come with the permission)
    } catch (e) {
      if (stream) stream.getTracks().forEach((t) => t.stop());
      if (c) c.close().catch(() => {});
      rec = null;
      say(e.name === "NotAllowedError" ? "The microphone is off for this page. Allow it in Chrome's site settings, then try again."
        : e.name === "NotFoundError" || e.name === "OverconstrainedError" ? "That microphone isn't there. Pick another one." : `Can't record: ${e.message}`);
      mics();
    }
    starting = false;
  }
  function tick() {
    if (!rec) return;
    $("time").textContent = `${(rec.n / rec.ctx.sampleRate).toFixed(1)} s`;
    level(rec.peak);
    rec.peak *= 0.85;
    requestAnimationFrame(tick);
  }
  async function stop(why = "") {
    const r = rec;
    if (!r) return;
    rec = null;
    r.stream.getTracks().forEach((t) => { t.onended = null; t.stop(); });
    if (r.lock) r.lock.release().catch(() => {});
    const sr = r.ctx.sampleRate;
    r.ctx.close().catch(() => {});
    $("rec").classList.remove("on");
    $("rec").setAttribute("aria-label", "Record");
    $("mic").disabled = false;
    $("hint").textContent = HINT;
    $("time").textContent = "0.0 s";
    level(0);
    const x = new Float32Array(r.n);
    let o = 0;
    for (const c of r.chunks) { x.set(c, o); o += c.length; }
    if (!x.some((v) => Math.abs(v) > 1e-4)) { say("Nothing came in. Check the microphone, or pick another one."); return; }
    await take(Float32Array.from(resample(x, sr, SMP.RATE)), "", true);
    if (why) say(why);
  }
  /* a new sound, stored at once -> it */
  async function take(raw, name, edit) {
    const [a, b] = autoTrim(raw).map((i) => ($("snap").checked ? nearZero(raw, i) : i));
    let n = 1;
    while (sounds.some((s) => s.name === `Sound ${n}`)) n++;
    const s = { id: crypto.randomUUID(), name: name || `Sound ${n}`, made: Date.now(), raw, a, b };
    sounds.unshift(s);
    if (edit) { cur = s; fresh = true; show("trim"); }
    try { await put(s); } catch (e) { keepFailed(e); }
    if (navigator.storage && navigator.storage.persist) navigator.storage.persist().catch(() => {});   // (not cleared when the phone runs low)
    return s;
  }

  /* ---- trimming ---- */
  let v0 = 0, v1 = 0, last = "a", drag = "", armed = 0;                   // the part of raw in view; the end moved last
  const wave = $("wave");
  function trimShow() {
    v0 = 0; v1 = cur.raw.length;
    last = "a";
    $("name").value = cur.name;
    disarm();
    draw();
  }
  function peaks(g, W, H, raw, from, to, colour) {
    const step = (to - from) / W;
    let top = 1e-3;
    for (const v of raw) top = Math.max(top, Math.abs(v));
    for (let x = 0; x < W; x++) {
      const i0 = Math.floor(from + x * step), i1 = Math.max(i0 + 1, Math.floor(from + (x + 1) * step));
      let lo = 0, hi = 0;
      for (let i = i0; i < i1 && i < raw.length; i++) { lo = Math.min(lo, raw[i]); hi = Math.max(hi, raw[i]); }
      g.fillStyle = colour(i0);
      const y = H / 2 - hi / top * H * 0.45, h = Math.max(1.5, (hi - lo) / top * H * 0.45);
      g.fillRect(x, y, 1, h);
    }
  }
  const css = (name) => getComputedStyle(document.documentElement).getPropertyValue(name).trim();
  const fit = (cv) => { const k = devicePixelRatio || 1; cv.width = Math.round(cv.clientWidth * k); cv.height = Math.round(cv.clientHeight * k); return cv.getContext("2d"); };
  function draw() {
    if (!cur || $("v-trim").hidden) return;
    const g = fit(wave), W = wave.width, H = wave.height, k = W / wave.clientWidth, on = css("--sk-t2"), off = css("--sk-line"), acc = css("--sk-acc");
    peaks(g, W, H, cur.raw, v0, v1, (i) => (i >= cur.a && i < cur.b ? on : off));
    g.fillStyle = acc;
    for (const e of ["a", "b"]) {
      const x = (cur[e] - v0) / (v1 - v0) * W;
      if (x < -1 || x > W + 1) continue;
      const px = Math.max(0, Math.min(W - 3 * k, x - 1.5 * k));
      g.fillRect(px, 0, 3 * k, H);
      g.fillRect(Math.max(0, Math.min(W - 18 * k, x - 9 * k)), H - 24 * k, 18 * k, 24 * k);
    }
    $("t0").textContent = `Start ${secs(cur.a)}`;
    $("t1").textContent = `End ${secs(cur.b)}`;
    const n = cur.b - cur.a;
    $("kept").textContent = `${secs(n)} kept`;
    $("shape").textContent = cur.env ? "Shape on" : "Shape";
    $("fits").textContent = n / SMP.RATE > SLOT_S ? `Too long for one FM-1 slot, which holds about ${Math.floor(SLOT_S)} seconds. You can still keep it.` : "";
    $("zout").disabled = v1 - v0 >= cur.raw.length;
    $("zin").disabled = v1 - v0 <= 256;
  }
  let saving = 0;
  function changed() {
    draw();
    clearTimeout(saving);
    const s = cur;
    saving = setTimeout(() => put(s).catch(keepFailed), 250);
  }
  function move(end, i) {
    const min = Math.min(cur.raw.length, 64);                             // (about 3 ms)
    if (end === "a") cur.a = Math.max(0, Math.min(cur.b - min, Math.round(i)));
    else cur.b = Math.min(cur.raw.length, Math.max(cur.a + min, Math.round(i)));
    last = end;
    changed();
  }
  const snap = (i) => ($("snap").checked ? nearZero(cur.raw, Math.round(i)) : i);
  $("snap").onchange = () => { try { localStorage.setItem("skipp-snap", $("snap").checked ? "1" : "0"); } catch (e) { /* not remembered */ } if ($("snap").checked && cur) { move("b", snap(cur.b)); move("a", snap(cur.a)); } };
  try { $("snap").checked = localStorage.getItem("skipp-snap") !== "0"; } catch (e) { /* on */ }
  const at = (e) => { const r = wave.getBoundingClientRect(); return v0 + (e.clientX - r.left) / r.width * (v1 - v0); };
  wave.addEventListener("pointerdown", (e) => {
    const i = at(e);
    drag = Math.abs(i - cur.a) < Math.abs(i - cur.b) ? "a" : "b";
    wave.setPointerCapture(e.pointerId);
    hush();
    move(drag, snap(i));
  });
  wave.addEventListener("pointermove", (e) => { if (drag) move(drag, snap(at(e))); });
  for (const t of ["pointerup", "pointercancel"]) wave.addEventListener(t, () => { drag = ""; });
  wave.addEventListener("keydown", (e) => {
    const d = { ArrowLeft: -1, ArrowRight: 1 }[e.key];
    if (!d) return;
    e.preventDefault();
    move(e.shiftKey ? "b" : "a", cur[e.shiftKey ? "b" : "a"] + d * Math.max(1, (v1 - v0) / 200));
  });
  function zoom(f) {                                                      // about the end moved last
    const c = Math.max(0, Math.min(1, (cur[last] - v0) / (v1 - v0)));
    [v0, v1] = zoomView(cur.raw.length, v0, v1, c, f, f < 1 ? c - 0.5 : 0);
    draw();
  }
  $("zin").onclick = () => zoom(0.5);
  $("zout").onclick = () => zoom(2);
  $("auto").onclick = () => { [cur.a, cur.b] = autoTrim(cur.raw).map(snap); hush(); changed(); };
  $("hear").onclick = () => {
    if (src) { hush(); return; }
    hear(cur, () => { $("hear").textContent = "Play"; });
    $("hear").textContent = "Stop";
  };
  $("name").addEventListener("input", () => { cur.name = $("name").value.trim() || "Sound"; changed(); });
  $("name").addEventListener("keydown", (e) => { if (e.key === "Enter") $("name").blur(); });
  $("done").onclick = () => { fresh = false; show("sounds"); };
  function disarm() { clearTimeout(armed); armed = 0; $("del").textContent = fresh ? "Record again" : "Delete"; $("del").classList.remove("ask"); }
  $("del").onclick = async () => {                                        // the second tap does it
    if (!armed) {
      $("del").textContent = fresh ? "Tap again to throw this one away" : "Tap again to delete";
      $("del").classList.add("ask");
      armed = setTimeout(disarm, 4000);
      return;
    }
    const s = cur, back = fresh ? "record" : "sounds";
    clearTimeout(saving);
    try { await store("readwrite", (o) => o.delete(s.id)); } catch (e) { say("Couldn't delete it."); return; }
    sounds = sounds.filter((x) => x !== s);
    disarm();
    fresh = false;
    show(back);
  };
  $("share").onclick = async () => {
    const f = new File([wavOf(normalize(render(cur)))], `${cur.name.replace(/[^\w #+-]+/g, "_")}.wav`, { type: "audio/wav" });
    if (navigator.canShare && navigator.canShare({ files: [f] })) {
      try { await navigator.share({ files: [f] }); return; } catch (e) { if (e.name === "AbortError") return; }
    }
    const a = document.createElement("a");
    a.href = URL.createObjectURL(f);
    a.download = f.name;
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 10000);
    say(`Saved ${f.name} to your downloads.`);
  };

  /* ---- slicing: one recording into several sounds ---- */
  let cuts = [], piece = 0, grab = -1;                                    // where each piece starts; the piece chosen; the cut held
  const pieceEnd = (i) => (i + 1 < cuts.length ? cuts[i + 1] : cur.b), GAP = Math.round(0.02 * SMP.RATE);   // (a piece is 20 ms at least)
  const zero = (i) => ($("snap").checked ? nearZero(cur.raw, Math.round(i)) : Math.round(i));
  function sliceShow() { $("how").value = "hits"; $("sens").value = 50; cutAll(); }
  function cutAll() {
    const how = $("how").value, n = cur.b - cur.a;
    cuts = how === "hits" ? findHits(cur.raw, cur.a, cur.b, $("sens").value / 100) : Array.from({ length: +how }, (_, i) => cur.a + i * n / how);
    cuts = cuts.map((p, i) => (i ? zero(p) : cur.a)).filter((p, i, all) => !i || (p - all[i - 1] >= GAP && cur.b - p >= GAP));
    $("sensrow").hidden = how !== "hits";
    piece = 0;
    cutsDraw();
  }
  function cutsDraw() {
    if (!cur || $("v-slice").hidden) return;
    const cv = $("cuts"), g = fit(cv), W = cv.width, H = cv.height, k = W / cv.clientWidth, n = cur.b - cur.a, X = (i) => (i - cur.a) / n * W;
    g.fillStyle = css("--sk-raise");
    g.fillRect(X(cuts[piece]), 0, X(pieceEnd(piece)) - X(cuts[piece]), H);
    const cols = [1, 2, 3, 4, 5, 6].map((i) => css(`--sk-t${i}`));
    let at = 0;
    peaks(g, W, H, cur.raw, cur.a, cur.b, (i) => { while (at + 1 < cuts.length && i >= cuts[at + 1]) at++; return cols[at % 6]; });
    g.fillStyle = css("--sk-acc");
    cuts.forEach((p, i) => { if (i) { g.fillRect(X(p) - k, 0, 2 * k, H); g.fillRect(X(p) - 7 * k, H - 20 * k, 14 * k, 20 * k); } });
    const c = cuts.length;
    $("piece").textContent = c > 1 ? `Piece ${piece + 1} of ${c}, ${secs(pieceEnd(piece) - cuts[piece])}. Tap a piece to hear it, drag a cut to move it.` : "One piece so far. Find more hits, or split it.";
    $("savecuts").textContent = `Save ${c} sounds`;
    $("savecuts").disabled = $("tokit").disabled = c < 2;
    $("join").disabled = piece + 1 >= c;
    $("split").disabled = c >= 16 || pieceEnd(piece) - cuts[piece] < 2 * GAP;
  }
  const hearPiece = () => hear({ raw: cur.raw, a: cuts[piece], b: pieceEnd(piece) });
  {
    const cv = $("cuts"), pos = (e) => { const r = cv.getBoundingClientRect(); return cur.a + (e.clientX - r.left) / r.width * (cur.b - cur.a); };
    cv.addEventListener("pointerdown", (e) => {
      const i = pos(e), near = 16 / cv.clientWidth * (cur.b - cur.a);
      grab = -1;
      cuts.forEach((p, j) => { if (j && Math.abs(p - i) < near && (grab < 0 || Math.abs(p - i) < Math.abs(cuts[grab] - i))) grab = j; });
      cv.setPointerCapture(e.pointerId);
      hush();
      if (grab > 0) return;
      piece = Math.max(0, cuts.findLastIndex((p) => p <= i));
      cutsDraw();
      hearPiece();
    });
    cv.addEventListener("pointermove", (e) => {
      if (grab < 1) return;
      cuts[grab] = Math.max(cuts[grab - 1] + GAP, Math.min(pieceEnd(grab) - GAP, zero(pos(e))));
      cutsDraw();
    });
    cv.addEventListener("pointerup", () => { if (grab > 0) { piece = grab; cutsDraw(); hearPiece(); } grab = -1; });
    cv.addEventListener("pointercancel", () => { grab = -1; });
  }
  $("how").onchange = () => { hush(); cutAll(); };
  $("sens").oninput = cutAll;
  $("split").onclick = () => { cuts.splice(piece + 1, 0, zero((cuts[piece] + pieceEnd(piece)) / 2)); cutsDraw(); hearPiece(); };
  $("join").onclick = () => { cuts.splice(piece + 1, 1); cutsDraw(); hearPiece(); };
  /* every piece a sound of its own, 0.1 s of the recording left round it so its ends can still be moved -> them, or null */
  async function savePieces() {
    const now = Date.now(), room = Math.round(0.1 * SMP.RATE), made = cuts.map((p, i) => {
      const e = pieceEnd(i), from = Math.max(0, p - room);
      return { id: crypto.randomUUID(), name: `${cur.name.slice(0, 20).trim()} ${i + 1}`, made: now - i, raw: cur.raw.slice(from, Math.min(cur.raw.length, e + room)), a: p - from, b: e - from };
    });
    try { await store("readwrite", (o) => { let q; for (const s of made) q = o.put(s); return q; }); } catch (e) { keepFailed(e); return null; }
    sounds = [...made, ...sounds].sort((x, y) => y.made - x.made);
    fresh = false;
    return made;
  }
  $("savecuts").onclick = async () => { const m = await savePieces(); if (m) { show("sounds"); say(`Saved ${m.length} sounds.`); } };
  $("tokit").onclick = async () => {
    const m = await savePieces();
    if (!m) return;
    out.mode = "kit";
    out.kit = LANES.map((_, i) => (m[i] ? m[i].id : ""));
    show("send");
    say(m.length > 8 ? `Saved ${m.length} sounds. The first 8 are in the kit.` : `Saved ${m.length} sounds and put them in the kit.`);
  };

  /* ---- shaping: an envelope over the waveform ---- */
  const long = () => (cur.b - cur.a) / SMP.RATE;
  let env = null, holds = "";                                             // on this screen always one; stored only when it does something
  function shapeShow() {
    const L = long();
    env = cur.env ? { ...cur.env } : { a: 0, d: L * 0.3, s: 1, r: 0 };   // (s 1: no change, yet every point can be grabbed)
    const sum = env.a + env.d + env.r;
    if (sum > L) for (const k of ["a", "d", "r"]) env[k] *= L / sum;     // (trimmed shorter since)
    envDraw();
  }
  function envSet(key, v) {
    const L = long(), rest = { a: env.d + env.r, d: env.a + env.r, r: env.a + env.d }[key];
    env[key] = key === "s" ? Math.max(0, Math.min(1, v)) : Math.max(0, Math.min(L - rest, v));
    if (env.a < 0.0005 && env.r < 0.0005 && env.s > 0.995) delete cur.env; else cur.env = { ...env };
    clearTimeout(saving);
    const s = cur;
    saving = setTimeout(() => put(s).catch(keepFailed), 250);
    envDraw();
  }
  function envDraw() {
    if (!cur || !env || $("v-shape").hidden) return;
    const cv = $("env"), g = fit(cv), W = cv.width, H = cv.height, k = W / cv.clientWidth, L = long(), x = cutFade(cur.raw, cur.a, cur.b), pad = 12 * k;
    let top = 1e-3;
    for (const v of x) top = Math.max(top, Math.abs(v));
    const y = shapeSound(x, env), half = H / 2 - pad;
    for (const [z, col] of [[x, css("--sk-line")], [y, css("--sk-t2")]]) {
      g.fillStyle = col;
      for (let px = 0; px < W; px++) {
        const i0 = Math.floor(px / W * z.length), i1 = Math.max(i0 + 1, Math.floor((px + 1) / W * z.length));
        let lo = 0, hi = 0;
        for (let i = i0; i < i1 && i < z.length; i++) { lo = Math.min(lo, z[i]); hi = Math.max(hi, z[i]); }
        g.fillRect(px, H / 2 - hi / top * half, 1, Math.max(1.5, (hi - lo) / top * half));
      }
    }
    const P = points(W, H, pad, L);
    g.strokeStyle = g.fillStyle = css("--sk-acc");
    g.lineWidth = 3 * k;
    g.beginPath();
    g.moveTo(0, env.a > 0 ? H / 2 : pad);
    for (const p of ["a", "d", "r"]) g.lineTo(...P[p]);
    g.lineTo(W, env.r > 0 ? H / 2 : P.r[1]);
    g.stroke();
    for (const p of ["a", "d", "r"]) { g.beginPath(); g.arc(Math.max(9 * k, Math.min(W - 9 * k, P[p][0])), P[p][1], 9 * k, 0, 7); g.fill(); }
    const ms = (v) => (v < 1 ? `${Math.round(v * 1000)} ms` : `${v.toFixed(2)} s`), knob = (v) => Math.round(Math.sqrt(v / L) * 100);
    $("ka").textContent = ms(env.a); $("kd").textContent = ms(env.d); $("kr").textContent = ms(env.r); $("ks").textContent = `${Math.round(env.s * 100)}%`;
    if (document.activeElement !== $("ea")) $("ea").value = knob(env.a);
    if (document.activeElement !== $("ed")) $("ed").value = knob(env.d);
    if (document.activeElement !== $("er")) $("er").value = knob(env.r);
    if (document.activeElement !== $("es")) $("es").value = Math.round(env.s * 100);
  }
  const points = (W, H, pad, L) => {                                      // full level at the top, silence on the centre line
    const y = H / 2 - env.s * (H / 2 - pad);
    return { a: [env.a / L * W, pad], d: [(env.a + env.d) / L * W, y], r: [(1 - env.r / L) * W, y] };
  };
  {
    const cv = $("env"), spot = (e) => { const r = cv.getBoundingClientRect(); return [e.clientX - r.left, e.clientY - r.top, r.width, r.height]; };
    const drag = (e) => {
      const [x, y, W, H] = spot(e), t = x / W * long();
      if (holds === "a") envSet("a", t);
      else { envSet("s", (H / 2 - y) / (H / 2 - 12)); envSet(holds, holds === "d" ? t - env.a : long() - t); }
    };
    cv.addEventListener("pointerdown", (e) => {
      const [x, y, W, H] = spot(e), P = points(W, H, 12, long());
      holds = ["a", "d", "r"].sort((p, q) => Math.hypot(P[p][0] - x, P[p][1] - y) - Math.hypot(P[q][0] - x, P[q][1] - y))[0];
      cv.setPointerCapture(e.pointerId);
      hush();
      document.activeElement.blur();
      drag(e);
    });
    cv.addEventListener("pointermove", (e) => { if (holds) drag(e); });
    cv.addEventListener("pointerup", () => { if (holds) hear(cur); holds = ""; });
    cv.addEventListener("pointercancel", () => { holds = ""; });
  }
  for (const [id, key] of [["ea", "a"], ["ed", "d"], ["er", "r"]]) $(id).oninput = () => envSet(key, ($(id).value / 100) ** 2 * long());
  $("es").oninput = () => envSet("s", $("es").value / 100);
  for (const id of ["ea", "ed", "es", "er"]) $(id).onchange = () => hear(cur);
  $("flat").onclick = () => { hush(); document.activeElement.blur(); delete cur.env; put(cur).catch(keepFailed); shapeShow(); };
  $("hearshape").onclick = () => { if (src) { hush(); return; } hear(cur, () => { $("hearshape").textContent = "Play"; }); $("hearshape").textContent = "Stop"; };
  for (const b of document.querySelectorAll(".back")) b.onclick = () => show("trim");
  $("slice").onclick = () => show("slice");
  $("shape").onclick = () => show("shape");

  /* ---- my sounds ---- */
  const day = (ms) => {
    const d = new Date(ms), n = new Date(), days = Math.round((new Date(n.getFullYear(), n.getMonth(), n.getDate()) - new Date(d.getFullYear(), d.getMonth(), d.getDate())) / 864e5);
    return days === 0 ? "today" : days === 1 ? "yesterday" : d.toLocaleDateString(undefined, { day: "numeric", month: "short" });
  };
  const el = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text) e.textContent = text; return e; };
  function list() {
    $("none").hidden = sounds.length > 0;
    $("list").replaceChildren(...sounds.map((s) => {
      const li = el("li"), p = el("button", "play"), o = el("button", "open"), cv = el("canvas");
      p.setAttribute("aria-label", `Play ${s.name}`);
      p.onclick = () => {
        if (p.classList.contains("on")) { hush(); return; }
        hear(s, () => p.classList.remove("on"));
        p.classList.add("on");
      };
      o.append(el("b", "", s.name), el("span", "sm", `${secs(s.b - s.a, 1)}, ${day(s.made)}`));
      o.onclick = () => { cur = s; fresh = false; show("trim"); };
      li.append(p, o, cv);
      return li;
    }));
    const cols = [1, 2, 3, 4, 5, 6].map((i) => css(`--sk-t${i}`));
    [...$("list").querySelectorAll("canvas")].forEach((cv, i) => {
      const s = sounds[i], g = fit(cv);
      peaks(g, cv.width, cv.height, render(s), 0, s.b - s.a, () => cols[i % 6]);
    });
  }
  $("add").onclick = () => $("file").click();
  $("file").addEventListener("change", async () => {
    const files = [...$("file").files];
    $("file").value = "";
    say();
    const bad = [];
    for (const f of files) {
      try {
        const z = await decodeFile(f);
        await take(Float32Array.from(z.raw.subarray(0, MAX_S * SMP.RATE)), f.name.replace(/\.[^.]*$/, "").slice(0, 24), false);
      } catch (e) { bad.push(f.name); }
    }
    list();
    if (bad.length) say(`Couldn't read ${bad.join(", ")}.`);
  });

  /* ---- the FM-1 on the cable ---- */
  let midi = null, fm = null, joining = false, want = false, busy = false;   // fm: { link, input, output, info, slots, names: [], tracks, sel, bank }
  const ask = async (r, o) => { const d = fm; if (!d) throw new Error("closed"); const a = await d.link.request(r, o); if (d !== fm) throw new Error("closed"); return a; };
  function chips() {
    for (const c of document.querySelectorAll(".chip")) {
      c.textContent = joining ? "Connecting" : fm ? "FM-1 connected" : "Connect FM-1";
      c.classList.toggle("on", !!fm);
      c.disabled = joining || !!fm;
    }
  }
  const redraw = () => { chips(); if (!$("v-send").hidden) sendShow(); if (!$("v-library").hidden) libShow(); };
  async function readSlots() { fm.slots = parse[CMD.SMP_INFO](await ask(req.smpInfo())).slots; }
  async function join(quiet = false) {
    if (joining || fm) return;
    if (!navigator.requestMIDIAccess) { if (!quiet) say("This browser can't reach the FM-1. Use Chrome on Android or a computer."); return; }
    joining = true; want = true;
    chips();
    if (!quiet) say();
    try {
      if (!midi) {
        try { midi = await navigator.requestMIDIAccess({ sysex: true }); }
        catch (e) { say("Chrome needs permission for MIDI devices to reach the FM-1. Allow it in the site settings, then try again."); return; }
        midi.onstatechange = ({ port: p }) => {
          if (fm && p.state === "disconnected" && (p.id === fm.input.id || p.id === fm.output.id)) leave("The FM-1 was unplugged.");
          else if (!fm && want && p.state === "connected" && p.type === "output" && UNIT_PORT.test(p.name || "")) { clearTimeout(join.tm); join.tm = setTimeout(() => join(true), 800); }
        };
      }
      const pairs = portPairs(midi);
      for (const [i, o] of pairs) {
        const link = new Link((d) => o.send(d), { timeout: 400 });
        i.onmidimessage = (e) => link.receive(e.data);
        try {
          if (i.open) await i.open();
          const info = parse[CMD.INFO](await link.request(req.info(), { timeout: 500, retries: 3 }));   // (the first frame can be lost)
          fm = { link, input: i, output: o, info, slots: [], names: [], tracks: [], sel: 0, bank: null };
          break;
        } catch (e) { link.close(); i.onmidimessage = null; }
      }
      if (!fm) {
        if (!quiet || pairs.length) say(pairs.length ? "The FM-1 isn't answering. If the Skipp editor is open in another tab, close it and try again." : "No FM-1 found. Plug it in with its USB cable and switch it on.");
        return;
      }
      await readSlots();
      say();
    } catch (e) { leave(e.message === "closed" ? "" : "The FM-1 stopped answering. Unplug it and try again."); }
    finally { joining = false; redraw(); }
  }
  function leave(why) {
    if (fm) { fm.link.close(); fm.input.onmidimessage = null; }
    fm = null;
    if (why) say(why);
    redraw();
  }
  for (const c of document.querySelectorAll(".chip")) c.onclick = () => join();
  /* fills USR(k + 1); after: what plays it -> done */
  async function fill(k, built, after, bar) {
    if (busy || !fm) return false;
    busy = true;
    hush();
    say();
    bar.hidden = false; bar.value = 0;
    redraw();
    let ok = false;
    try {
      await sendSlot(ask, k, built, (n) => { bar.value = n / built.data.length; });
      if (fm.info.skiff & 32) await ask(req.smpMix(k, built.zones.map(() => [127, 0, 0])));   // (each sound's LEVEL, REV, DLY as new)
      ok = true;
      say(`USR${k + 1} is ready. ${after}`);
    } catch (e) {
      say(e.message === "closed" ? `The FM-1 was unplugged while sending. USR${k + 1} may be empty now: connect it and send again.`
        : `USR${k + 1} didn't take it, and may be empty now. Stop the music and send again. (${e.message})`);
    }
    try { if (fm) await readSlots(); } catch (e) { /* read again at the next connection */ }
    bar.hidden = true;
    busy = false;
    redraw();
    return ok;
  }
  const PLAYS = { kit: (n) => `On a DRUM track, set KIT to ${n}.`, keys: (n) => `On a SAMPLE track, set SET to ${n}.`, loop: (n) => `On a SLICE track, set SOURCE to ${n}.` };
  /* a slot that holds something is asked about first: the button's second tap does it (a slot can't be read back) */
  let asking = null;
  function unask() { if (asking) { clearTimeout(asking.tm); const a = asking; asking = null; a.undo(); } }
  function sure(k, key, show, undo) {
    if (!fm.slots[k] || !fm.slots[k].zones || (asking && asking.key === key)) { unask(); return true; }
    unask();
    asking = { key, undo, tm: setTimeout(unask, 5000) };
    show(`Replace ${fm.slots[k].name || "the sound"} in USR${k + 1}?`);
    return false;
  }

  /* ---- send: sounds of the phone into a slot ---- */
  let out = { slot: 0, mode: "kit", kit: LANES.map(() => ""), one: "", root: 60, name: "" };
  try { out = { ...out, ...JSON.parse(localStorage.getItem("skipp-send") || "{}") }; } catch (e) { /* the default */ }
  const PAD = ["Kick", "Snare", "Clap", "Closed hat", "Open hat", "Tom", "Rim", "Bell"];
  const byId = (id) => sounds.find((s) => s.id === id);
  const outName = () => (out.name || (out.mode === "one" && byId(out.one) ? byId(out.one).name : out.mode === "kit" ? "KIT" : "SOUND")).toUpperCase().normalize("NFKD").replace(/[^A-Z0-9 ._+&-]/g, "").trim().slice(0, 8) || "SOUND";
  const picked = () => (out.mode === "kit" ? out.kit : [out.one]).map(byId).filter(Boolean);
  const choose = (sel, value) => { sel.replaceChildren(new Option(sounds.length ? "Tap to add" : "No sounds yet", ""), ...sounds.map((s) => new Option(`${s.name} (${secs(s.b - s.a, 1)})`, s.id))); sel.value = byId(value) ? value : ""; };
  function sendShow() {
    unask();
    try { localStorage.setItem("skipp-send", JSON.stringify(out)); } catch (e) { /* not remembered */ }
    $("slots").replaceChildren(...[0, 1, 2].map((k) => {
      const b = el("button", "", `USR${k + 1}`), u = fm && fm.slots[k];
      b.append(el("small", "", !fm ? "Not connected" : u && u.zones ? u.name || "In use" : "Empty"));
      b.setAttribute("aria-pressed", String(out.slot === k));
      b.disabled = busy;
      b.onclick = () => { out.slot = k; sendShow(); };
      return b;
    }));
    for (const b of $("mode").children) b.setAttribute("aria-pressed", String(b.dataset.m === out.mode));
    $("pads").hidden = out.mode !== "kit";
    $("one").hidden = out.mode !== "one";
    $("pads").replaceChildren(...LANES.map((_, l) => {
      const lab = el("label", byId(out.kit[l]) ? "on" : ""), sel = el("select");
      lab.style.setProperty("--c", `var(--sk-t${l % 6 + 1})`);
      choose(sel, out.kit[l]);
      sel.onchange = () => { out.kit[l] = sel.value; if (byId(sel.value)) hear(byId(sel.value)); sendShow(); };
      lab.append(el("b", "", PAD[l]), sel);
      return lab;
    }));
    choose($("which"), out.one);
    $("root").value = String(out.root);
    if (document.activeElement !== $("sname")) $("sname").value = out.name;
    $("sname").placeholder = outName();
    const all = picked(), n = all.reduce((a, s) => a + s.b - s.a, 0), over = n / 2 > SMP.MAX_DATA;
    $("used").textContent = `${secs(n, 1)} of ${SLOT_S.toFixed(1)} s used${over ? ". That's too long for one slot: trim a sound or take one out." : ""}`;
    $("used").classList.toggle("over", over);
    $("send").textContent = busy ? "Sending" : fm ? `Send to USR${out.slot + 1}` : joining ? "Connecting" : "Connect FM-1";
    $("send").disabled = busy || joining || (!!fm && (!all.length || over));
  }
  for (const b of $("mode").children) b.onclick = () => { out.mode = b.dataset.m; sendShow(); };
  $("root").append(...Array.from({ length: 73 }, (_, i) => i + 24).map((n) => new Option(["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"][n % 12] + (Math.floor(n / 12) - 1), n)));
  $("which").onchange = () => { out.one = $("which").value; if (byId(out.one)) hear(byId(out.one)); sendShow(); };
  $("root").onchange = () => { out.root = +$("root").value; sendShow(); };
  $("sname").addEventListener("input", () => { out.name = $("sname").value; $("sname").placeholder = outName(); });
  $("sname").addEventListener("keydown", (e) => { if (e.key === "Enter") $("sname").blur(); });
  $("send").onclick = async () => {
    if (!fm) { join(); return; }
    const k = out.slot, b = $("send");
    if (!sure(k, "send", (q) => { b.textContent = `${q} Tap again`; }, () => sendShow())) return;
    let built;
    try {
      if (out.mode === "one") { const s = byId(out.one); built = buildSlot(outName(), [{ s: normalize(render(s)), root: out.root }]); }
      else built = buildSlot(outName(), kitZones(out.kit.map(byId).map((s) => {   // every sound as loud as the loudest: recordings differ a lot
        if (!s) return null;
        const x = render(s);
        let top = 1e-9;
        for (const v of x) top = Math.max(top, Math.abs(v));
        return { raw: x, a: 0, b: x.length, lvl: 1 / top };
      })));
    } catch (e) { say(`Can't make the slot: ${e.message}`); return; }
    await fill(k, built, PLAYS[out.mode === "kit" ? "kit" : "keys"](`USR${k + 1}`), $("prog"));
  };

  /* ---- library: presets on the tracks, sample sets in the slots ---- */
  let ltab = "presets", eng = null, last1 = "";                           // eng: an engine's number, or "user"; last1: the preset set last
  for (const b of $("ltab").children) b.onclick = () => { ltab = b.dataset.m; hush(); setStop(); libShow(); };
  function libShow() {
    unask();
    for (const b of $("ltab").children) b.setAttribute("aria-pressed", String(b.dataset.m === ltab));
    $("presets").hidden = ltab !== "presets";
    $("sets").hidden = ltab !== "sets";
    if (ltab === "sets") setsShow(); else presetsShow();
  }
  let reading = false;
  async function presetsShow() {
    const box = $("names");
    $("tracks").hidden = !fm;
    $("engine").parentElement.hidden = !fm;
    if (!fm) { box.replaceChildren(); const b = el("button", "", joining ? "Connecting" : "Connect the FM-1 to see its presets"); b.style.gridColumn = "1 / -1"; b.disabled = joining; b.onclick = () => join(); box.append(b); return; }
    if (reading) return;
    reading = true;
    try {
      const d = fm, t = parse[CMD.TRACK](await ask(req.track()));
      d.sel = t.sel; d.tracks = t.tracks;
      if (eng === null) eng = t.tracks[t.sel].engine;
      if (!$("engine").options.length || $("engine").fm !== d) {
        $("engine").fm = d;
        $("engine").replaceChildren(...engineOrder(d.info.engines).map((e) => new Option(d.info.engines[e], e)), new Option("Your saved sounds", "user"));
      }
      $("engine").value = String(eng);
      if (eng === "user" && !d.bank) {
        d.bank = [];
        for (let total = 1; d.bank.length < total;) { const r = parse[CMD.UP_LIST](await ask(req.upList(d.bank.length, UP.LIST_MAX))); total = r.total; if (!r.count) break; d.bank.push(...r.slots); }
      } else if (eng !== "user" && !d.names[eng]) d.names[eng] = parse[CMD.NAMES](await ask(req.names(eng))).names;
      presetsDraw(d);
    } catch (e) { if (e.message !== "closed") say("The FM-1 didn't answer. Try again."); }
    reading = false;
  }
  function presetsDraw(d) {
    $("tracks").replaceChildren(...d.tracks.map((t, k) => {
      const b = el("button", "", `T${k + 1}`);
      b.append(el("small", "", d.info.engines[t.engine] || ""));
      b.setAttribute("aria-pressed", String(k === d.sel));
      b.onclick = async () => { try { await ask(req.track(k)); eng = d.tracks[k].engine; last1 = ""; } catch (e) { return; } presetsShow(); };
      return b;
    }));
    const now = d.tracks[d.sel], rows = eng === "user"
      ? d.bank.map((u, i) => ({ i, name: u.name, engine: u.engine, used: u.used })).filter((u) => u.used)
      : d.names[eng].map((name, i) => ({ i, name, engine: eng })).filter((x) => aliasOf(d.names[eng], x.i) === x.i);
    const refused = rows.length && eng !== "user" && lightRefuses(d.info, d.sel, eng);
    $("names").replaceChildren(...(refused || !rows.length ? [el("p", "sm", refused ? `Track ${d.sel + 1} can't play ${d.info.engines[eng]}. Pick another track or engine.` : "Nothing saved on the FM-1 yet.")] : rows.map((x) => {
      const b = el("button", "", x.name), key = `${eng}/${x.i}`;
      b.classList.toggle("on", last1 ? last1 === key : eng !== "user" && now.engine === eng && now.preset === x.i);
      b.onclick = async () => {
        if (lightRefuses(d.info, d.sel, x.engine)) { say(`Track ${d.sel + 1} can't play ${d.info.engines[x.engine]}.`); return; }
        try {
          if (eng === "user") { if (parse[CMD.UP_LOAD](await ask(req.upLoad(x.i))).rc) throw new Error("rc"); }
          else await ask(req.preset(eng, x.i));
          last1 = key;
          say();
        } catch (e) { if (e.message !== "closed") say(`Couldn't load ${x.name}. Try again.`); return; }
        presetsShow();
      };
      return b;
    })));
  }
  $("engine").onchange = () => { eng = $("engine").value === "user" ? "user" : +$("engine").value; if (fm && eng === "user") fm.bank = null; last1 = ""; presetsShow(); };

  const LIB = new URL("../library/", location.href), PACKS = "https://raw.githubusercontent.com/Klokwurk/skipp-samples/main/packs/";   // (sent-in packs: as the editor's Samples tab)
  const KIND = { keys: "Instrument", kit: "Drum kit", loop: "Loop" }, files = new Map();
  let sets = null, playing = null;
  async function index(base) {
    const r = await fetch(new URL("index.json", base)), j = r.ok ? await r.json() : null;
    if (!j || j.format !== "skipp-library" || j.version !== 1) throw new Error("no library");
    return j.libraries.map((m) => ({ ...m, base: String(base) }));
  }
  const setFiles = (m) => {
    const key = m.base + m.id;
    if (!files.has(key)) {
      const p = Promise.all(m.files.map(async (f) => {
        const r = await fetch(new URL(`${m.id}/${f.file}`, m.base));
        if (!r.ok) throw new Error(`HTTP ${r.status}`);
        return { ...await decodeFile(new File([await r.blob()], f.file)), ...f };
      }));
      p.catch(() => files.delete(key));
      files.set(key, p);
    }
    return files.get(key);
  };
  function setStop() { if (playing) { clearTimeout(playing.tm); for (const x of playing.src) try { x.stop(); } catch (e) { /* ended */ } playing.b.classList.remove("on"); playing = null; } }
  const BAR = [["KICK", 0], ["HATCL", 0], ["HATCL", 2], ["SNARE", 4], ["HATCL", 4], ["KICK", 6], ["HATOP", 6], ["KICK", 8], ["HATCL", 8], ["TOM", 11], ["SNARE", 12], ["CLAP", 12], ["HATCL", 12], ["BELL", 14]];
  async function setHear(m, b) {
    const was = playing && playing.b === b;
    setStop();
    if (was) return;
    ctx = ctx || new AudioContext();
    ctx.resume().catch(() => {});
    const p = playing = { b, src: [], tm: 0 };
    b.classList.add("on");
    try {
      const fs = await setFiles(m);
      if (playing !== p) return;
      const t0 = ctx.currentTime + 0.05;
      let end = 0;
      const at1 = (f, when) => {
        const buf = ctx.createBuffer(1, f.raw.length, SMP.RATE), x = ctx.createBufferSource();
        buf.getChannelData(0).set(f.raw);
        x.buffer = buf; x.connect(ctx.destination); x.start(t0 + when);
        p.src.push(x);
        end = Math.max(end, when + buf.duration);
      };
      if (m.kind === "kit") for (const [lane, st] of BAR) { const f = fs.find((x) => x.lane === lane); if (f) at1(f, st * 0.125); }
      else fs.forEach((f, i) => at1(f, i * 0.45));
      p.tm = setTimeout(() => { if (playing === p) setStop(); }, end * 1000 + 100);
    } catch (e) { if (playing === p) setStop(); say(`Couldn't open ${m.title}. Save the app for offline, or check the connection.`); }
  }
  async function setsShow() {
    if (!sets) {
      try { sets = await index(LIB); } catch (e) { $("setlist").replaceChildren(el("p", "sm", "The library isn't on this phone yet. Open it once with a connection, or tap Save for offline.")); return; }
      index(PACKS).then((p) => { if (p.length) { sets.push(...p); if (!$("v-library").hidden && ltab === "sets") setsShow(); } }, () => { /* none, or no connection */ });
    }
    setStop();
    $("setlist").replaceChildren(...["keys", "kit", "loop"].flatMap((k) => sets.filter((m) => m.kind === k)).map((m) => {
      const box = el("div", "set"), p = el("button", "play"), text = el("div"), seg = el("div", "seg");
      p.setAttribute("aria-label", `Listen to ${m.title}`);
      p.onclick = () => setHear(m, p);
      text.append(el("b", "", m.title), el("span", "sm", `${KIND[m.kind]}. ${m.about}`));
      seg.append(...[0, 1, 2].map((s) => {
        const b = el("button", "", `USR${s + 1}`), back = () => { b.classList.remove("ask"); b.textContent = `USR${s + 1}`; };
        b.setAttribute("aria-label", `Load ${m.title} into USR${s + 1}`);
        b.disabled = busy;
        b.onclick = async () => {
          if (!fm) { await join(); if (fm) say(`Connected. Tap USR${s + 1} again to load ${m.title}.`); return; }
          if (!sure(s, m.base + m.id + s, (q) => { say(`${q} Tap USR${s + 1} again to do it.`); b.classList.add("ask"); }, back)) return;
          setStop();
          let built;
          try {
            const fs = await setFiles(m);
            built = buildSlot(m.name, m.kind === "kit" ? kitZones(LANES.map((n) => { const f = fs.find((x) => x.lane === n); return f ? { ...f, lvl: 1 } : null; })) : fs.map((f) => ({ s: f.s, root: f.root })));
          } catch (e) { say(`Couldn't open ${m.title}. Save the app for offline, or check the connection.`); return; }
          await fill(s, built, PLAYS[m.kind](`USR${s + 1}`), $("lprog"));
        };
        return b;
      }));
      box.append(p, text, seg);
      return box;
    }));
  }

  /* ---- colours: the FM-1's themes ---- */
  function wear(name) {
    const th = PAL_BUILTIN.find((x) => x.name === name) || PAL_BUILTIN[0], c = th.c, root = document.documentElement.style, light = luma565(c[0]) > 128;
    const own = { bg: c[0], tile: c[1], raise: mix565(c[1], c[2], 14), fg: c[2], label: mix565(c[0], c[2], 70), line: mix565(c[0], c[2], 22), value: c[3], acc: c[4] };
    for (let k = 1; k <= 6; k++) own[`t${k}`] = c[4 + k];
    for (const [k, v] of Object.entries(own)) { if (th === PAL_BUILTIN[0]) root.removeProperty(`--sk-${k}`); else root.setProperty(`--sk-${k}`, hex565(v)); }
    root.colorScheme = light ? "light" : "dark";
    $("theme").value = th.name;
    document.querySelector("meta[name=theme-color]").content = css("--sk-bg");
    document.querySelector("canvas.sea").hidden = th.name === "HI-CON" || th.name === "PAPER";   // (as on the FM-1: no sea in these two)
    dispatchEvent(new CustomEvent("sea-colours", { detail: th === PAL_BUILTIN[0] ? { tracks: ["#ff7a59", "#2dd4bf", "#facc50", "#60b0ff", "#e88cdc", "#b2e86e"], sky: "#082431", sea: "#031a26", acc: "#ffba4a", foam: "#f6faf6" }
      : { tracks: c.slice(5).map(hex565), sky: hex565(c[1]), sea: hex565(c[0]), acc: hex565(c[4]), foam: hex565(c[2]) } }));
    try { localStorage.setItem("skipp-theme", th.name); } catch (e) { /* not remembered */ }
    draw();
    if (!$("v-sounds").hidden) list();
  }
  $("theme").append(...PAL_BUILTIN.map((x) => new Option(x.name, x.name)));
  $("theme").onchange = () => wear($("theme").value);

  /* ---- without a connection: the site's own sw.js keeps every file of the site ---- */
  const keep = $("keep");
  const kept = async () => { for (const k of await caches.keys()) if (k.startsWith("skipp-") && await (await caches.open(k)).match(location.href.split(/[?#]/)[0])) return true; return false; };
  const ready = () => { keep.textContent = "Works offline"; keep.disabled = true; };
  if (!("serviceWorker" in navigator)) keep.hidden = true;
  else {
    const reg = navigator.serviceWorker.register("../sw.js").catch(() => { keep.hidden = true; });
    kept().then((y) => { if (y) ready(); }, () => {});
    keep.onclick = async () => {
      keep.disabled = true;
      try {
        await reg;
        const sw = (await navigator.serviceWorker.ready).active, ch = new MessageChannel();
        await new Promise((res, rej) => {
          ch.port1.onmessage = (e) => { const m = e.data; if (m.done) res(); else if (m.error) rej(new Error(m.error)); else keep.textContent = `Saving ${Math.round(m.n / m.of * 100)}%`; };
          sw.postMessage("keep", [ch.port2]);
        });
        ready();
      } catch (e) { keep.disabled = false; keep.textContent = "Save for offline"; say("Couldn't save the app for offline use. Try again with a connection."); }
    };
  }

  /* ---- start ---- */
  $("rec").onclick = () => (rec ? stop() : start());
  $("mic").onchange = () => { try { localStorage.setItem("skipp-mic", $("mic").value); } catch (e) { /* not remembered */ } };
  if (navigator.mediaDevices) { navigator.mediaDevices.addEventListener("devicechange", () => { if (!rec) mics(); }); mics(); }
  document.addEventListener("visibilitychange", () => { if (document.hidden && rec) stop("Recording stopped when you left the app. What it recorded is kept."); });
  addEventListener("resize", () => { draw(); cutsDraw(); envDraw(); });
  for (const b of document.querySelectorAll("nav button")) b.onclick = () => { if (rec) return; setStop(); say(); fresh = false; show(b.dataset.v); };
  show("record");
  let theme = "";
  try { theme = localStorage.getItem("skipp-theme"); } catch (e) { /* the first */ }
  wear(theme);
  chips();
  if (navigator.permissions && navigator.requestMIDIAccess) navigator.permissions.query({ name: "midi", sysex: true }).then((p) => { if (p.state === "granted") join(true); }, () => {});   // (allowed before: no tap needed)
  store("readonly", (o) => o.getAll()).then((all) => { sounds = [...sounds, ...all].sort((x, y) => y.made - x.made); if (!$("v-sounds").hidden) list(); redraw(); },
    () => say("This browser can't keep sounds here. A private window may be the reason."));
}
