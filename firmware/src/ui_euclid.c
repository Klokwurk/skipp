/* SPDX-License-Identifier: GPL-3.0-only */
/* (Skipp, Jason's) SEQ > EUCLID: a kit's or a sample grid's eight lanes as rings round one centre, lane 1 outermost, all
 * going round while it plays. KNOB 1 HITS spreads them as evenly as they go, KNOB 2 STEPS is the lane's own length (1 ..
 * 64; the pattern's LEN: it follows that), KNOB 3 ROTATE turns the ring, KNOB 4 or PRESETS the LANE (a pad played picks
 * its own). Nothing is made up: a knob writes the lane's steps of the grid (NOTES), so what a lane plays is what the grid
 * shows, and a lane written by hand is a ring here as it is until HITS spreads it. Idea: JIANT's EUCLID (look only).
 * A sheet of one window (ui.c sheet_t), included by ui_input.c. */
static struct {
    uint8_t win, was[3];                               /* the sheet's window; what the last knob turned: track, lane, knob */
    uint8_t rot[NTRK][NLANE];                          /* where a ring was turned to (0 hits, or every step: it can't show) */
    uint8_t hand[NTRK];                                /* bit l: STEPS leaves the lane's steps as they are */
} ec;
static int ec_even(uint64_t h, uint32_t n, uint32_t r)  /* ring h of n steps is its hits spread evenly from step r on */
{
    uint32_t p, k = (uint32_t)__builtin_popcountll(h);
    for (p = 0; p < n; p++)
        if (((h >> ((p + r) % n)) & 1u) != (uint64_t)(p * k % n < k))
            return 0;
    return 1;
}
static uint64_t ec_read(const track_t *t, uint32_t l, uint32_t n, uint64_t *acc)
{
    uint64_t h = 0;
    uint32_t i;
    for (*acc = 0, i = 0; i < n; i++) {
        h |= (uint64_t)((grid_lanes(t, &t->step[i]) >> l) & 1u) << i;
        *acc |= (uint64_t)((grid_accents(t, &t->step[i]) >> l) & 1u) << i;
    }
    return h;
}
/* how far ring h is turned: as it was, else the first turn that fits, else (by hand) its first hit; *even: it is even */
static uint32_t ec_turn(const track_t *t, uint32_t l, uint64_t h, uint32_t n, int *even)
{
    uint32_t r = ec.rot[trk_index(t)][l] % n;
    *even = 1;
    if (ec_even(h, n, r))
        return r;
    for (r = 0; r < n; r++)
        if (ec_even(h, n, r))
            return r;
    *even = 0;
    return (uint32_t)__builtin_ctzll(h);               /* (no hits is even) */
}
static void ec_write(track_t *t, uint32_t l, uint32_t n, uint64_t h, uint64_t acc)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        uint32_t on = (uint32_t)(h >> i) & 1u, a = (uint32_t)(acc >> i) & 1u;
        const step_t *s = &t->step[i];
        if (((grid_lanes(t, s) >> l) & 1u) == on && ((grid_accents(t, s) >> l) & 1u) == (on & a))
            continue;
        grid_hit(t, i, l, on);
        if (on)
            grid_acc(t, i, l, a);
    }
}
static uint64_t ec_spread(uint32_t k, uint32_t n, uint32_t r)
{
    uint64_t h = 0;
    uint32_t p;
    for (p = 0; p < n; p++)
        h |= (uint64_t)(p * k % n < k) << ((p + r) % n);
    return h;
}
static void ec_pick(int32_t s) { ui.lane = (uint8_t)clamp((int32_t)(ui.lane % NLANE) + s, 0, NLANE - 1); }
static void ec_knob(uint32_t k, int32_t s)
{
    track_t *t = TSEL;
    fine_t *f = &fine[trk_index(t)];
    uint32_t tk = trk_index(t), l = ui.lane % NLANE, n = ring_len(t, l), hits, r, nn, m;
    uint64_t acc, h;
    int even;
    if (k == 3u) {
        ec_pick(s > 0 ? 1 : -1);
        return;
    }
    if (ec.was[0] != tk + 1u || ec.was[1] != l || ec.was[2] != k)
        undo.after = 0;                                /* (another lane, another knob: an undo of its own) */
    ec.was[0] = (uint8_t)(tk + 1u);
    ec.was[1] = (uint8_t)l;
    ec.was[2] = (uint8_t)k;
    h = ec_read(t, l, n, &acc);
    r = ec_turn(t, l, h, n, &even);
    hits = (uint32_t)__builtin_popcountll(h);
    if (k == 1u) {                                     /* STEPS */
        nn = (uint32_t)clamp((int32_t)n + s, 1, NSTEP);
        m = ring_mask(f) | 1u << l;
        if (nn != (uint32_t)t->p[P_SLEN] && !fine_room(motion_count(t), f->n, m)) {
            ui_message("AUTOMATION FULL");
            return;
        }
        run_undo(t, "EUCLID");
        if (!even)
            ec.hand[tk] |= (uint8_t)(1u << l);
        f->len[l] = nn == (uint32_t)t->p[P_SLEN] ? 0u : (uint8_t)nn;
        if (!((ec.hand[tk] >> l) & 1u))
            ec_write(t, l, nn, ec_spread(hits < nn ? hits : nn, nn, ec.rot[tk][l] = (uint8_t)(r % nn)), acc);
    } else if (k == 0u) {                              /* HITS */
        run_undo(t, "EUCLID");
        ec.hand[tk] &= (uint8_t)~(1u << l);
        ec.rot[tk][l] = (uint8_t)r;
        ec_write(t, l, n, ec_spread((uint32_t)clamp((int32_t)hits + s, 0, (int32_t)n), n, r), acc);
    } else {                                           /* ROTATE: as it is, its accents along */
        run_undo(t, "EUCLID");
        nn = (uint32_t)((s % (int32_t)n + (int32_t)n) % (int32_t)n);
        ec.rot[tk][l] = (uint8_t)((r + nn) % n);
        for (h = ec_read(t, l, n, &acc); nn; nn--) {
            h = ((h << 1) | (h >> (n - 1u) & 1u)) & (~0ull >> (64u - n));
            acc = ((acc << 1) | (acc >> (n - 1u) & 1u)) & (~0ull >> (64u - n));
        }
        ec_write(t, l, n, h, acc);
    }
    t->seq_active = 1;
    run_done(t);
}
static void ec_cards(void)
{
    const track_t *t = TSEL;
    uint32_t l, n, hits, r;
    uint64_t acc, h;
    int even;
    char val[12];
    if (drum_track(t)) {
        lane_follow(&ui.lane);
    } else if (last_note != lane_seen) {               /* (a sample grid's pad) */
        lane_seen = last_note;
        if (sample_grid_lane(last_note) < NLANE)
            ui.lane = (uint8_t)sample_grid_lane(last_note);
    }
    l = ui.lane % NLANE;
    n = ring_len(t, l);
    h = ec_read(t, l, n, &acc);
    r = ec_turn(t, l, h, n, &even);
    hits = (uint32_t)__builtin_popcountll(h);
    fmt_int(val, (int32_t)hits);
    draw_column(0, "HITS", val, even ? "" : "BY HAND", hits ? VR_LIVE : VR_DIM, (int32_t)(hits * 1000u / n), ICON_NONE);
    fmt_int(val, (int32_t)n);
    draw_column(1, "STEPS", val, fine[trk_index(t)].len[l] ? "OWN" : "=LEN", VR_LIVE, (int32_t)(n * 1000u / NSTEP), ICON_NONE);
    fmt_int(val, (int32_t)r);
    draw_column(2, "ROTATE", val, "", hits ? VR_LIVE : VR_DIM, (int32_t)(r * 1000u / n), ICON_NONE);
    draw_column(3, "LANE", grid_lane_name(t, l), "", VR_LIVE, (int32_t)l * 1000 / 7, ICON_AUTO);
}
static uint32_t ec_sig(void)
{
    const track_t *t = TSEL;
    uint32_t h = steps_hash(t) + ui.lane * 104723u + drum_mute[trk_index(t)] * 2654435761u;
    return h ^ ((song.playing ? t->seq_idx : 0xFFFFu) * 31u + (uint32_t)t->p[P_SLEN] * 6007u);
}
static const char *ec_title(void) { return "EUCLID"; }

#define EC_X 68                                         /* the rings' centre, on the panel's canvas */
#define EC_Y 68
static void ec_dot(uint32_t l, uint32_t i, uint32_t n, int32_t d, uint16_t c)   /* step i of n on ring l: d px */
{
    int32_t r = 62 - (int32_t)l * 7;
    uint32_t a = (uint32_t)(((uint64_t)i << 32) / n);   /* (from the top, clockwise) */
    int32_t x = EC_X * 32768 + r * sine_i(a), y = EC_Y * 32768 - r * sine_i(a + 0x40000000u);
    x = ((x + 16384) >> 15) - d / 2;
    y = ((y + 16384) >> 15) - d / 2;
    if (d > 4)
        cv_rrect(x, y, d, d, d / 2, c, T_SURF);
    else
        cv_rect(x, y, d, d, c);
}
/* the rings: a circle each, the selected lane's brighter, a dot a step, the hits larger (accented: ACCENT), where each
 * is now white; beside them the lanes by name, their hits / steps (a length of its own: ACCENT) */
static void graph_euclid(const track_t *t, uint16_t c)
{
    uint32_t l, i, n, hits, sel = ui.lane % NLANE, at;
    char b[8];
    for (l = 0; l < NLANE; l++) {
        uint64_t acc, h = ec_read(t, l, n = ring_len(t, l), &acc);
        int me = l == sel, off = !sample_grid_track(t) && ((drum_mute[trk_index(t)] >> l) & 1u);
        int32_t y = 5 + (int32_t)l * 16, d = me ? 7 : 5;
        uint16_t row = me ? T_RAISE : T_SURF;
        for (i = 0; i < 400u - 45u * l; i++)            /* (a point a pixel) */
            ec_dot(l, i, 400u - 45u * l, 1, me ? T_MID : T_RAISE);
        for (i = 0; n <= 32u && i < n; i++)
            if (!((h >> i) & 1u))
                ec_dot(l, i, n, me ? 3 : 2, T_MID);
        at = ring_pos(t, l);
        if (at < n && !((h >> at) & 1u))
            ec_dot(l, at, n, 3, T_TEXT);
        for (i = 0; i < n; i++)
            if ((h >> i) & 1u)
                ec_dot(l, i, n, d, i == at ? T_TEXT : off ? T_DIM : (acc >> i) & 1u ? T_ACCENT : c);
        if (me)
            cv_rrect(138, y, 98, 15, 3, T_RAISE, T_SURF);
        hits = (uint32_t)__builtin_popcountll(h);
        fmt_kn(b, (int32_t)hits, (int32_t)n);
        cv_text_on(143, y + 1, &AF_S, grid_lane_name(t, l), off ? T_DIM : me ? T_ACCENT : T_MID, row);
        cv_text_r(231, y + 1, &AF_S, b, fine[trk_index(t)].len[l] ? T_ACCENT : hits ? T_TEXT : T_DIM, row);
    }
}
