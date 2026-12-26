// SPDX-License-Identifier: GPL-3.0-only
// The sea of Skipp's HOME screen (firmware/src/ui_skipp.c): a half-set sun, and six waves, one a track, from track 6 at
// the horizon to track 1 in front. Any <canvas class="sea" data-px="4"> gets one; data-px is the size of a pixel (data-px-phone in a narrow window),
// data-base the address of this folder. The ship sails to the right: every wave comes towards it, the near ones faster.
// A made-up loop plays under it all (BPM, NOTES): a note lifts its track's wave and breaks its crests into whitecaps, and
// the skipper nods on beats 2 and 4, his head (skipper-head.png) behind his coat (skipper-body.png), both PNGs at 1x.
(() => {
  "use strict";
  const BPM = 92, NOTES = ["x.....x...x.....", "....x.......x...", "x..x..x.........", "........x..x....", "x...............", "........x......."];
  let TRACKS = ["#ff7a59", "#2dd4bf", "#facc50", "#60b0ff", "#e88cdc", "#b2e86e"];       // 1 .. 6
  let SKY = "#082431", SEA = "#031a26", ACC = "#ffba4a", FOAM = "#f6faf6";
  // another theme's colours: dispatchEvent(new CustomEvent("sea-colours", { detail: { tracks, sky, sea, acc, foam } }))
  addEventListener("sea-colours", ({ detail: c }) => { TRACKS = c.tracks; SKY = c.sky; SEA = c.sea; ACC = c.acc; FOAM = c.foam; });
  const LEVEL = [0.70, 0.48, 0.31, 0.18, 0.09, 0.02], BODY = [0.52, 0.47, 0.42, 0.36, 0.31, 0.26];
  const rgb = (c) => [1, 3, 5].map((i) => parseInt(c.slice(i, i + 2), 16));
  const mix = (a, b, t) => { const p = rgb(a), q = rgb(b); return `rgb(${p.map((v, i) => Math.round(v + (q[i] - v) * t)).join(",")})`; };
  const still = matchMedia("(prefers-reduced-motion: reduce)");
  const image = (src) => { const im = new Image(); im.src = src; return im; };

  for (const cv of document.querySelectorAll("canvas.sea")) {
    const base = cv.dataset.base || "", g = cv.getContext("2d");
    const head = image(base + "skipper-head.png"), body = image(base + "skipper-body.png");
    let W = 0, H = 0, seen = true, last = 0;
    const size = () => {
      const px = +(innerWidth < 700 && cv.dataset.pxPhone || cv.dataset.px || 4);
      W = cv.width = Math.max(80, Math.ceil(cv.clientWidth / px));
      H = cv.height = Math.max(40, Math.ceil(cv.clientHeight / px));
    };
    const rect = (c, x, y, w, h) => { g.fillStyle = c; g.fillRect(Math.round(x), Math.round(y), w, h); };
    const ago = (k, step) => { for (let i = 0; i < 32; i++) if (NOTES[k][(Math.floor(step) - i + 32) % 16] === "x") return step % 1 + i; return 32; };
    function draw(t) {
      const step = t * BPM / 15 % 32, beat = step / 4;                                       // two bars of sixteenths
      const hz = Math.round(H * 0.4), sx = Math.round(W * 0.78), r = Math.max(8, Math.round(H * 0.15));
      rect(SKY, 0, 0, W, hz);
      for (let i = 0; i < 4; i++) rect(mix(SKY, TRACKS[0], 0.06 * (i + 1)), 0, hz - (4 - i) * Math.round(H * 0.045), W, Math.round(H * 0.045) + 1);
      for (let i = 0, n = W >> 4; i < n; i++) {                                              // the stars, always the same ones
        const x = (i * 7919 + 31) % W, y = (i * 5077 + 5) % Math.max(6, hz - Math.round(H * 0.22));
        rect(i % 3 ? "#6a7173" : "#acb6b4", x, y, 1, 1);
      }
      for (let y = 0; y < r; y++) {                                                        // the sun, coral at the horizon
        const w = Math.floor(Math.sqrt(r * r - y * y));
        rect(mix(TRACKS[0], ACC, y / r), sx - w, hz - 1 - y, 2 * w + 1, 1);
      }
      for (const [k, dy] of [[0, 0], [1, 5]]) {                                              // two gulls
        const x = Math.round((W * (0.42 + 0.13 * k) + t * (1.2 + k * 0.5)) % (W + 12)) - 6, y = Math.round(hz * 0.42) + dy;
        const up = Math.floor(t * 2 + k) % 4 === 0 ? 0 : 1;
        rect("#acb6b4", x - 2, y - up, 2, 1); rect("#acb6b4", x, y, 1, 1); rect("#acb6b4", x + 1, y - up, 2, 1);
      }
      rect(SEA, 0, hz, W, H - hz);
      const d = H - hz;
      for (let k = 5; k >= 0; k--) {
        const near = 1 - k / 6, y0 = hz + LEVEL[k] * d + d * 0.06 * near, len = 16 + 52 * near * near;
        const a = ago(k, step), hit = Math.min(1, a * 2) * Math.exp(-Math.max(0, a - 0.5) / 3.5);   // (a note: up fast, down slowly)
        const amp = (0.6 + d * 0.075 * near) * (0.8 + 0.15 * Math.sin(t * 0.5 + k * 1.7) + 0.3 * hit), roll = t * (3 + 27 * near * near);
        const fill = mix(SEA, TRACKS[k], BODY[k]), crest = mix(TRACKS[k], FOAM, 0.12), wash = mix(TRACKS[k], FOAM, 0.55);
        const cap = hit * (2 + 9 * near), deep = 1 + Math.round(3 * near * hit);
        for (let x = 0; x < W; x++) {
          const u = (x + roll + k * 23) / len, s = 1 - 2 * Math.abs(Math.sin(u * Math.PI / 2)), y = Math.round(y0 - amp * s);
          const off = (u - 2 * Math.round(u / 2)) * len;                                     // from the crest; < 0 is its face, ahead
          rect(fill, x, y, 1, H - y);
          rect(crest, x, y, 1, k > 3 ? 1 : 2);
          if (cap > 1.2 && off > -cap && off < cap * 0.5) {                                          // a whitecap, spilling down the face
            const h = Math.max(1, Math.round(deep * (1 - Math.abs(off) / cap)));
            rect(FOAM, x, y - (k < 4 ? 1 : 0), 1, h + (k < 4 ? 1 : 0));
            if (k < 4 && off < 0 && (Math.round(-off) * 5 + k) % 7 < 4) rect(wash, x, y + h, 1, 1);
            if (k < 2 && hit > 0.6 && off > 0 && Math.round(off) % 3 === 1) rect(FOAM, x, y - 3, 1, 1);   // spray, left behind
          }
        }
      }
      if (body.naturalWidth && head.naturalWidth) {
        const nod = beat % 2 >= 1 && beat % 1 < 0.42 ? 1 : 0, top = H - body.naturalHeight;
        g.drawImage(head, 0, top + nod);
        g.drawImage(body, 0, top);
      }
    }
    const frame = (now) => {
      if (seen && !document.hidden && now - last > 50) { last = now; draw(now / 1000); }
      if (!still.matches) requestAnimationFrame(frame);
    };
    size();
    new ResizeObserver(() => { size(); draw(still.matches ? 4 : performance.now() / 1000); }).observe(cv);
    new IntersectionObserver((es) => { seen = es[es.length - 1].isIntersecting; }).observe(cv);
    for (const im of [head, body]) im.addEventListener("load", () => { if (still.matches) draw(4); });
    still.addEventListener("change", () => requestAnimationFrame(frame));
    addEventListener("sea-colours", () => draw(still.matches ? 4 : performance.now() / 1000));
    draw(4);
    requestAnimationFrame(frame);
  }
})();
