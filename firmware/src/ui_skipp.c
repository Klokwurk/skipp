/* SPDX-License-Identifier: GPL-3.0-only */
/* (Skipp) Skipp's own drawing: water where Skiff has blocks. HOME's scope is the sea at dusk, a layer of waves a
 * track, back to the horizon, and the skipper at the wheel looking out over it; HOME's steps are crests on a waterline;
 * the cards' gauges and the footer's rule have a wave's edge. Our own pixel drawings (tools/gen_sprites.py), on the
 * canvas (cv_*) when ux.skipp: every THEME but HI-CON and PAPER, which stay as before. Included by ui_graph.c. */

/* a sprite (tools/gen_sprites.py): {w, h, bits a pixel, the pixels MSB first}. spr_px: pixel i's key (1..), 0 none;
 * ui_sprite draws them each z x z in their colours (cols[key - 1]), leaving the rest as they are */
#include "ui_sprites.h"
static uint32_t spr_px(const uint8_t *art, uint32_t i)
{
    uint32_t b = art[2], k = i * b;
    return (uint32_t)(art[3u + (k >> 3)] << 8 | art[4u + (k >> 3)]) >> (16u - b - (k & 7u)) & ((1u << b) - 1u);
}
static void ui_sprite(int32_t x, int32_t y, const uint8_t *art, const uint16_t *cols, int32_t z)
{
    uint32_t w = art[0], j, i;
    for (j = 0; j < art[1]; j++)
        for (i = 0; i < w; i++) {
            uint32_t v = spr_px(art, j * w + i);
            if (v)
                cv_rect(x + (int32_t)i * z, y + (int32_t)j * z, z, z, cols[v - 1u]);
        }
}
#define SK_SIN(ph) sine_i((uint32_t)(ph))              /* (dsp.c sine_i: a turn is 2^32, +-32767) */

/* the skipper at the wheel, 68 x 62, z times that, his coat's foot at the scene's (x, foot), the corner of his mouth
 * down. Playing, he nods on beats 2 and 4, one of his pixels: down fast, held a moment, up again; his head and beard in one
 * piece, the beard behind his coat and arm */
static void sk_skipper(int32_t x, int32_t foot, int32_t z)
{
    static const uint16_t COLS[15] = {RGB(244, 246, 238), RGB(176, 190, 196), RGB(10, 16, 26), RGB(255, 200, 80),
                                    RGB(240, 170, 128), RGB(190, 112, 84), RGB(236, 240, 236), RGB(160, 176, 184),
                                    RGB(30, 52, 84), RGB(62, 96, 138), RGB(176, 44, 56), RGB(108, 24, 40),
                                    RGB(168, 104, 60), RGB(92, 54, 36), RGB(255, 190, 130)};
    uint32_t at, step;
    int32_t nod = 0;
    if (song.playing && z > 1 && (step = div_samples(2)) != 0u) {   /* (the splash: no tempo yet, a step of 0) */
        at = (launch_steps + 4u) % 8u * 64u + launch_pos * 64u / step;   /* since beat 2 or 4, 256 a beat */
        nod = at >= 120u ? 0 : at < 16u || at >= 88u ? 1 : 2;
    }
    ui_sprite(x + 8 * z, foot - 61 * z + nod, SPR_SKIPPER_HEAD, COLS, z);
    ui_sprite(x, foot - 39 * z, SPR_SKIPPER_BODY, COLS, z);
}

/* a filled band w x h, its top edge small waves (a row, 8 px a wave) */
static void sk_wave_bar(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)
{
    static const uint8_t E[8] = {1, 1, 0, 0, 0, 0, 1, 1};
    int32_t i;
    for (i = 0; i < w; i++)
        cv_rect(x + i, y + E[i & 7], 1, h - E[i & 7], c);
}

/* HOME's steps (ui_home.c): a note a crest on the waterline, a tie its swell running on, nothing a ripple */
static void sk_step(int32_t x, int32_t y, int32_t h, int kind, uint16_t on, uint16_t off)
{
    if (kind == 2) {
        cv_rect(x + 2, y, 3, 1, on);
        cv_rect(x + 1, y + 1, 5, 2, on);
        cv_rect(x, y + 3, 7, h - 3, on);
    } else {
        int32_t top = kind ? h * 5 / 8 : h - 3;
        cv_rect(x, y + top, 4, h - top, kind ? on : off);
        cv_rect(x + 4, y + top + 1, 4, h - top - 1, kind ? on : off);
    }
}

/* the sea: sky and a setting sun, then NTRK layers of waves from the horizon to the ship, track 1 the nearest. A layer
 * is always in its track's colour (0.9, Jason's ask: the six told apart in silence too): silent or muted it lies calm and
 * the colour faded, the louder the higher and the fuller, its crest brighter.
 * They come in from the right, toward him, the near ones faster; as a track's note peaks (cap, 1000 falling to 0) its crests break
 * white, the foam down the side they roll to */
static void sk_sea(int32_t x0, int32_t x1, int32_t hy, int32_t foot, const int16_t *lv, const int16_t *cap, uint32_t ms,
                   int32_t z)
{
    static const uint8_t AT[NTRK] = {70, 48, 31, 18, 9, 2};   /* a layer's mean level under the horizon, of 100 */
    int32_t k, i, x, d = foot - hy, sx = x0 + (x1 - x0) * 78 / 100, r = d / 5 + 2;
    uint16_t deep;
    for (i = 0; i < 4; i++)                          /* the glow over the horizon */
        cv_rect(x0, hy - (4 - i) * 5, x1 - x0, 5, ux_mix(T_SURF, T_TRK(0), 5 + i * 7));
    for (i = 0; z > 1 && i < 9; i++)                /* the first stars */
        cv_rect(x0 + 14 + (i * 83 + 20) % 211, 4 + (i * 37) % (hy - 30), 1 + (i & 1), 1 + (i & 1), ux_mix(T_SURF, T_TEXT, 30 + 5 * i));
    for (i = 0; i < 2; i++) {                        /* two gulls */
        int32_t gx = x0 + (x1 - x0) * (55 + 9 * i) / 100, gy = hy * 5 / 9 - 7 * i, f = ms / 260u + (uint32_t)i & 1u;
        cv_rect(gx, gy + f, 3, 1, T_MID);
        cv_rect(gx + 3, gy + 1, 1, 1, T_MID);
        cv_rect(gx + 4, gy + f, 3, 1, T_MID);
    }
    for (i = 0; i < r; i++) {                        /* the sun, half down */
        int32_t w = 0;
        while ((w + 1) * (w + 1) + i * i <= r * r)
            w++;
        cv_rect(sx - w, hy - i - 1, 2 * w, 1, ux_mix(T_TRK(0), T_ACCENT, 100 * i / r));
    }
    deep = ux.light ? T_BG : ux_mix(T_BG, 0, 50);      /* (what they fade to: darker than BG, whose hue would tint them) */
    for (k = NTRK - 1; k >= 0; k--) {
        int32_t y0 = hy + d * AT[k] / 100, l = lv ? lv[k] : 500, near = NTRK - k, st = k > 3 ? 1 : 2;
        int32_t amp = 1 + near / 3 + l * (near + 3) / 1000, y1 = k ? hy + d * AT[k - 1] / 100 + 6 : foot;
        uint32_t q = 0x01100000u + (uint32_t)k * 0x00700000u, ph = ms * (900000u + (uint32_t)near * 170000u);
        uint16_t c = ux_mix(deep, T_TRK(k), 34 + l * 54 / 1000);
        uint16_t top = ux_mix(ux_mix(deep, T_TRK(k), 58 + l * 42 / 1000), T_TEXT, l * 22 / 1000);
        int32_t wc = cap && l > 30 ? cap[k] : 0;
        for (x = x0; x < x1; x += 2) {
            uint32_t a = (uint32_t)(x - x0) * q + ph + (uint32_t)k * 0x35000000u;
            int32_t s = SK_SIN(a), w = SK_SIN(a * 2u / 5u - ph / 8u), y, e = y1 + (k ? 10 : 0);
            s = 32767 - 2 * (s < 0 ? -s : s);        /* (a crest sharp, a trough wide, as water's; every few one higher) */
            y = y0 - amp * ((s * 3 + w) / 4) / 32767;
            cv_rect(x, y, 2, st, top);
            cv_rect(x, y + st, 2, (e > foot ? foot : e) - y - st, c);
            if (s > 20000 && l > 30)                 /* foam under the crest */
                cv_rect(x, y + st, 2, st, ux_mix(c, top, 55));
            if (wc > 80) {                           /* a whitecap: from the crest (h 0) 1/5 of a wave ahead, 1/16 behind */
                int32_t h = (int32_t)(a * 2u) >> 16, r1 = (h < 0 ? 13000 : 4000) * wc / 1000, in = r1 - (h < 0 ? -h : h);
                if (in > 0)
                    cv_rect(x, y - (in * 2 > r1), 2, 1 + st * 2 * in / r1 + (h >> 10 & 1), RGB(244, 246, 238));
            }
            if (k < 2 && s < -26000)                 /* a glint in the trough */
                cv_rect(x, y + 6 + 5 * (k == 0), 2, 1, ux_mix(c, top, 35));
        }
    }
    sk_skipper(x0, foot, z);
}
