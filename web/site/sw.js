// SPDX-License-Identifier: GPL-3.0-only
// Skipp's site without a connection: every file of a release (listed by web/make_site.py) is kept when a page asks for it
// ("keep", the front page's button) and served from that copy when the network does not answer. With a connection the
// network's copy is used, so a new release shows at once.
const BUILD = "skipp-/*BUILD*/", FILES = "/*FILES*/";
self.addEventListener("install", () => self.skipWaiting());
self.addEventListener("activate", (e) => e.waitUntil((async () => {
  const old = (await caches.keys()).filter((k) => k.startsWith("skipp-") && k !== BUILD);
  if (old.length && !(await caches.has(BUILD))) await keep();        // kept before: the new release takes its place whole
  for (const k of old) await caches.delete(k);
  await self.clients.claim();
})()));
async function keep(tell = () => {}) {
  const c = await caches.open(BUILD);
  let n = 0;
  try {
    const queue = FILES.slice();
    await Promise.all(Array.from({ length: 6 }, async () => {
      for (let f; (f = queue.shift()) !== undefined;) {
        const r = await fetch(new URL(f, self.registration.scope), { cache: "no-cache" });
        if (!r.ok) throw new Error(`${f}: ${r.status}`);
        await c.put(new URL(f, self.registration.scope), r);
        tell({ n: ++n, of: FILES.length });
      }
    }));
  } catch (err) { await caches.delete(BUILD); throw err; }           // all of it or nothing
}
self.addEventListener("message", (e) => {
  if (e.data !== "keep" || !e.ports[0]) return;
  const say = (m) => e.ports[0].postMessage(m);
  e.waitUntil(keep(say).then(() => say({ done: true }), (err) => say({ error: String(err.message || err) })));
});
self.addEventListener("fetch", (e) => {
  const u = new URL(e.request.url);
  if (e.request.method !== "GET" || u.origin !== location.origin || !u.href.startsWith(self.registration.scope)) return;
  e.respondWith((async () => {
    const kept = () => caches.match(e.request, { ignoreSearch: true });
    try {
      const r = await fetch(e.request);
      return r.ok ? r : (await kept()) || r;
    } catch (err) {
      const k = await kept();
      if (k) return k;
      throw err;
    }
  })());
});
