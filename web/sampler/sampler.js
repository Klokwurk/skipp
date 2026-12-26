// SPDX-License-Identifier: GPL-3.0-only
// Skipp's phone sampler: record from the phone's microphone or a plugged-in one, trim, and keep the sounds in the
// browser's own storage (IndexedDB), with nothing plugged in and no connection. A sound is
//   { id, name, made: ms, raw: Float32Array at SMP.RATE, a, b }     (raw stays whole: a trim can always be undone)
// Every change is stored at once, a new recording as soon as it stops, so closing the page loses nothing.
// Sound code shared with the editor: ../samples.js.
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
    for (const x of ["record", "trim", "sounds"]) $("v-" + x).hidden = x !== v;
    for (const b of document.querySelectorAll("nav button")) {
      if (b.dataset.v === (v === "trim" ? (fresh ? "record" : "sounds") : v)) b.setAttribute("aria-current", "page");
      else b.removeAttribute("aria-current");
    }
    hush();
    if (v === "sounds") list();
    if (v === "trim") trimShow();
  }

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
    const x = takeSample(s.raw, s.a, s.b), buf = ctx.createBuffer(1, x.length, SMP.RATE), d = buf.getChannelData(0);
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
    const [a, b] = autoTrim(raw);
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
  const at = (e) => { const r = wave.getBoundingClientRect(); return v0 + (e.clientX - r.left) / r.width * (v1 - v0); };
  wave.addEventListener("pointerdown", (e) => {
    const i = at(e);
    drag = Math.abs(i - cur.a) < Math.abs(i - cur.b) ? "a" : "b";
    wave.setPointerCapture(e.pointerId);
    hush();
    move(drag, i);
  });
  wave.addEventListener("pointermove", (e) => { if (drag) move(drag, at(e)); });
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
  $("auto").onclick = () => { [cur.a, cur.b] = autoTrim(cur.raw); hush(); changed(); };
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
    const f = new File([wavOf(takeSample(cur.raw, cur.a, cur.b))], `${cur.name.replace(/[^\w #+-]+/g, "_")}.wav`, { type: "audio/wav" });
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

  /* ---- my sounds ---- */
  const day = (ms) => {
    const d = new Date(ms), n = new Date(), days = Math.round((new Date(n.getFullYear(), n.getMonth(), n.getDate()) - new Date(d.getFullYear(), d.getMonth(), d.getDate())) / 864e5);
    return days === 0 ? "today" : days === 1 ? "yesterday" : d.toLocaleDateString(undefined, { day: "numeric", month: "short" });
  };
  function list() {
    $("none").hidden = sounds.length > 0;
    const el = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text) e.textContent = text; return e; };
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
      peaks(g, cv.width, cv.height, s.raw.subarray(s.a, s.b), 0, s.b - s.a, () => cols[i % 6]);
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
  addEventListener("resize", draw);
  for (const b of document.querySelectorAll("nav button")) b.onclick = () => { if (rec) return; say(); fresh = false; show(b.dataset.v); };
  show("record");
  store("readonly", (o) => o.getAll()).then((all) => { sounds = [...sounds, ...all].sort((x, y) => y.made - x.made); if (!$("v-sounds").hidden) list(); },
    () => say("This browser can't keep sounds here. A private window may be the reason."));
}
