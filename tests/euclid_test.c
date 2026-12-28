/* SPDX-License-Identifier: GPL-3.0-only */
/* Skipp 0.9.3: SEQ > EUCLID and the drum lanes with a length of their own (fine.c ring_step, ui_euclid.c), on the real
 * sources: what plays when, what the knobs write, that the lengths go where the pattern goes, and that a pattern without
 * any packs as before. Built and run by tests/run_tests.sh. */
#define UI_TEST_NO_MAIN 1
static void fm1_wdt_feed(void);                         /* (sample_record.c: with the recorder built in) */
#include "ui_test.c"
#if FELUCCA_SAMPLER                                     /* (the recorder's and the USB side's: not here) */
int usb_audio_switch() { return 0; }
static void sample_record_draw(void) {}
int sample_record_input() { return 0; }
#endif

static uint32_t STEP;
static uint64_t at_[NLANE];                             /* the steps from PLAY (0..63) each lane played on */
static track_t *kit(void)                               /* T4: DRUM, 16 steps of 1/16, empty */
{
    track_t *t;
    ui_power_on();
    sel_set(3);
    t = TSEL;
    set_engine_of(t, ENGI_DRUM);
    track_defaults_steps(t);
    t->p[P_SLEN] = 16; t->p[P_SDIV] = 2; t->p[P_SGATE] = 64; t->p[P_SSWING] = 0; t->p[P_DIR] = 0;
    song.g[G_SWING] = 0;
    song.g[G_BPM] = 120;
    memset(&ec, 0, sizeof ec);
    ui.lane = 0;
    go_page(GR_EUCLID);
    STEP = div_samples(2);
    for (uint32_t i = 0; i < 40u; i++) events_block(CTL), frame();
    return t;
}
static uint32_t newest(const track_t *t, uint32_t p)
{
    uint32_t i, a = 0;
    for (i = 0; i < NVOICE; i++)
        if (t->v[i].active && t->v[i].note == p && t->v[i].age > a)
            a = t->v[i].age;
    return a;
}
static void go(track_t *t, uint32_t n0, uint32_t n1)     /* steps n0 .. n1 - 1 after PLAY (n0 0: PLAY) */
{
    uint32_t n, l, a, was[NLANE];
    for (l = 0; l < NLANE; l++)
        was[l] = newest(t, grid_lane_notes(t)[l]);
    if (!n0) {
        memset(at_, 0, sizeof at_);
        seq_start();
    }
    for (n = n0 * STEP / CTL; n < n1 * STEP / CTL; n++) {
        events_block(CTL);
        for (l = 0; l < NLANE; l++)
            if ((a = newest(t, grid_lane_notes(t)[l])) > was[l]) {
                was[l] = a;
                at_[l] |= 1ull << ((n * CTL + CTL / 2u) / STEP % 64u);
            }
    }
}
static void tool(uint32_t w) { key_down(white(w)); frame(); key_up(white(w)); frame(); }
static void halt(void) { seq_stop(); events_block(CTL); }
static uint64_t every(uint64_t ring, uint32_t len)       /* a ring over 64 steps */
{
    uint64_t m = 0;
    uint32_t i;
    for (i = 0; i < 64u; i++)
        m |= (ring >> (i % len) & 1u) << i;
    return m;
}
static uint64_t ring(uint32_t l) { uint64_t a; return ec_read(TSEL, l, ring_len(TSEL, l), &a); }
static void lane(uint32_t l) { ui.lane = (uint8_t)l; frame(); ui.lane = (uint8_t)l; }

int main(void)
{
    int bad = 0, ok;
    track_t *t = kit();
    uint8_t *len = fine[3].len, r0[BK_REC], r1[BK_REC];
    step_t was[NSTEP];
    fine_t fn;
    uint64_t acc, r;
    uint32_t i, k, n, p;

    ok = cur_page()->graph == GR_EUCLID && page_visible(ui.page);
    set_engine_of(t, 0);
    ok &= !page_visible(ui.page);
    bad += check("SEQ > EUCLID: a kit's page; no melodic track's", ok);

    t = kit();
    turn(EN_K1, 4);                                     /* KICK 4 of 16 */
    ok = ring(0) == 0x1111u && !len[0];
    turn(EN_K3, 2);
    ok &= ring(0) == 0x4444u;
    lane(2);
    turn(EN_K1, 3); turn(EN_K2, -11);                   /* CLAP 3 of 5 */
    ok &= len[2] == 5u && ring(2) == ec_spread(3, 5, 0) && ring(0) == 0x4444u;
    for (n = 1; n <= NSTEP; n++)                        /* (every k of n: k hits, no two gaps more than one apart) */
        for (k = 1; k <= n; k++) {
            uint32_t lo = 99, hi = 0, g = 0;
            r = ec_spread(k, n, 0);
            ok &= (uint32_t)__builtin_popcountll(r) == k && (r & 1u);
            for (p = 1; p <= n; p++)
                if (++g, (r >> (p % n)) & 1u)
                    lo = g < lo ? g : lo, hi = g > hi ? g : hi, g = 0;
            ok &= hi - lo <= 1u;
        }
    bad += check("HITS spreads evenly, ROTATE turns, STEPS gives a lane its own length; the others stay", ok);
    go(t, 0, 64);
    ok = at_[0] == every(0x4444u, 16) && at_[2] == every(ring(2), 5) && !at_[1];
    halt();
    go(t, 0, 7); halt();
    go(t, 0, 20); halt();
    ok &= at_[2] == (every(ring(2), 5) & 0xFFFFFu);
    bad += check("  5 against 16 as it plays, four bars; from its first step at every PLAY", ok);
    go(t, 0, 6);
    lane(2);
    turn(EN_K2, 1); turn(EN_K1, 1);                     /* 4 of 6, while it plays */
    r = ring(2);
    go(t, 6, 40);
    ok = len[2] == 6u && r == ec_spread(4, 6, 0) && (at_[2] >> 6 & 0x3FFFFFFFFull) == (every(r, 6) >> 6 & 0x3FFFFFFFFull);
    halt();
    bad += check("  a knob turned while it plays: heard on, no restart", ok);
    t->p[P_DIR] = 1;
    go(t, 0, 32); halt();
    ok = at_[2] == (every(ring(2), 6) & 0xFFFFFFFFu);
    t->p[P_DIR] = 0;
    bad += check("  the track backwards: the ring goes on round", ok);

    t = kit();                                          /* by hand */
    for (i = 0; i < 16u; i++) grid_hit(t, i, 1, i == 0u || i == 3u || i == 4u || i == 11u);
    grid_acc(t, 3, 1, 1);
    lane(1);
    memcpy(was, t->step, sizeof was);
    turn(EN_K3, 1);
    ok = ring(1) == (1u << 1 | 1u << 4 | 1u << 5 | 1u << 12) && ((void)ec_read(t, 1, 16, &acc), acc == 1u << 4);
    turn(EN_K3, -1);
    ok &= !memcmp(was, t->step, sizeof was);
    host_ticks += 24000000u * 3u; frame();
    turn(EN_K2, -9);
    ok &= len[1] == 7u && !memcmp(was, t->step, sizeof was);
    host_ticks += 24000000u * 3u; frame();
    turn(EN_K2, 9);
    ok &= !len[1] && !memcmp(was, t->step, sizeof was);
    bad += check("a lane written by hand: ROTATE turns it as it is, accents along; STEPS leaves its steps", ok);
    turn(EN_K1, 1);
    ok = ring(1) == ec_spread(5, 16, 0) && ((void)ec_read(t, 1, 16, &acc), !acc || acc == 1u << 3);
    undo_step(0);
    ok &= !memcmp(was, t->step, sizeof was);
    bad += check("  HITS spreads it; an undo: by hand again", ok);
    lane(4);
    turn(EN_K1, 1); turn(EN_K1, 1); turn(EN_K1, 1); turn(EN_K3, 3);
    r = ring(4);
    turn(EN_K1, -3); turn(EN_K1, 3);
    ok = ring(4) == r && r == ec_spread(3, 16, 3);
    turn(EN_K4, 1);
    ok &= ui.lane == 5u;
    turn(EN_PRESET, -1);
    ok &= ui.lane == 4u;
    bad += check("  down to no hits and up: turned as it was; KNOB 4 and PRESETS the lane", ok);

    t = kit();                                          /* kept */
    lane(0); turn(EN_K1, 4);
    ok = bk_pack(r0, t) && !r0[BK_REC - 1u];
    lane(7); turn(EN_K1, 5); turn(EN_K2, -4);
    lane(3); turn(EN_K1, 7); turn(EN_K2, 48);
    ok &= len[7] == 12u && len[3] == 64u && bk_pack(r1, t) && r1[BK_REC - 1u] == 128u;
    ok &= !memcmp(r0 + BK_MOT, r1 + BK_MOT, BK_REC - BK_MOT - 9u);
    bk_fine_get(&fn, t->step, r1);
    ok &= !fn.n && !memcmp(fn.len, len, NLANE);
    bad += check("in a pattern's record: 9 bytes more, none without a length", ok);
    memcpy(was, t->step, sizeof was);
    bank_put(3, 0, 0);
    track_defaults_steps(t);
    trk_pid[3] = 0;
    t->step[0] = (step_t){.time = ST_NOTE, .hit = 1};
    ok = !len[7] && !len[3] && !bank_put(3, 1, 0);
    ok &= !ent_go(3, 0) && len[7] == 12u && len[3] == 64u && !memcmp(was, t->step, sizeof was);
    bad += check("  another variation: without; back: as they were", ok);
    (void)ent_go(3, 1);
    seq_start();
    for (i = 0; i < 4u * STEP / CTL; i++) events_block(CTL);
    ok = !bank_switch(3, 0);
    for (i = 0; i < 12u * STEP / CTL + 40u; i++) events_block(CTL);
    ok &= len[7] == 12u && ring_cnt[3] <= 1u;
    halt();
    bad += check("  launched live: they come in with it, from their first step", ok);
    project_save(1);
    track_defaults_steps(&trk[3]);                      /* (gone from the track, its pattern as saved) */
    trk_pid[3] = 0;
    project_load(1);
    ok = len[7] == 12u && len[3] == 64u && !memcmp(was, trk[3].step, sizeof was);
    bad += check("  a project saved and loaded", ok);
    fn = (fine_t){.n = FINE_N};
    memset(fn.len, 5, NLANE);
    ok = fine_room(37, FINE_N, 1) && !fine_room(38, FINE_N, 1) && !fine_room(MOTION_MAX, 0, 1) && fine_room(61, 0, 1);
    for (i = 0; i < 61u; i++) (void)motion_set_lock(&trk[3], i, P_DLY, 10);
    ok &= motion_count(&trk[3]) == 61u;
    (void)motion_set_lock(&trk[3], 62, P_DLY, 10);
    ok &= motion_count(&trk[3]) == 61u && motion_full;
    motion_full = 0;
    bad += check("  they and the automation share the record: a full one says so", ok);

    t = kit();                                          /* recorded, muted, tools */
    lane(2); turn(EN_K2, -11);                          /* CLAP: 5 steps, empty */
    song.rec = 1u << 3;
    seq_start();
    for (i = 0; i < 7u * STEP / CTL + 2u; i++) events_block(CTL);   /* in step 8: its 3rd */
    rec_note(t, grid_lane_notes(t)[2], 100);
    ok = ring(2) == 1u << 2 && !(t->step[7].hit & 4u);
    for (i = 0; i < STEP * 3u / 4u / CTL; i++) events_block(CTL);   /* past the middle: the next one, heard once */
    p = newest(t, grid_lane_notes(t)[2]);
    rec_note(t, grid_lane_notes(t)[2], 100);
    ok &= ring(2) == (1u << 2 | 1u << 3);
    for (i = 0; i < STEP / CTL; i++) events_block(CTL);
    ok &= newest(t, grid_lane_notes(t)[2]) == p;
    rec_note(t, grid_lane_notes(t)[0], 100);
    ok &= (t->step[8].hit | t->step[9].hit) & 1u;
    song.rec = 0;
    halt();
    bad += check("REC: into the lane's own round, the other lanes as ever", ok);
    ord_sil = 1u << 3;
    go(t, 0, 20);
    ok = !at_[2];
    ord_sil = 0;
    go(t, 20, 40);
    ok &= at_[2] == (every(ring(2), 5) & 0xFFFFF00000ull);
    halt();
    bad += check("on a muted place of the play order: silent, counting on", ok);
    grid_hit(t, 15, 0, 1); grid_hit(t, 5, 0, 1);
    n = (uint32_t)ring(2);
    (void)tl_do(t, TL_LEFT, 0);
    ok = ring(2) == n && len[2] == 5u && (t->step[14].hit & 1u) && !(t->step[14].hit & 4u);
    ok &= t->step[2].time == ST_NOTE && (t->step[2].hit & 4u);
    (void)tl_do(t, TL_LREV, 2);
    ok &= ring(2) != n || n == (1u << 2 | 1u << 3);
    (void)tl_do(t, TL_CLEAR, 0);
    ok &= !len[2] && seq_is_empty(t);
    undo_step(0);
    ok &= len[2] == 5u && ring(2);
    bad += check("SEQ TOOLS: SHIFT leaves its ring, CLEAR takes the length too, an undo brings it back", ok);

    t = kit();                                          /* a sample grid; a stop with one sounding */
    set_engine_of(t, ENGI_SAMPLE);
    for (i = 0; i < 40u; i++) events_block(CTL), frame();
    t->p[P_SGATE] = TP[P_SGATE].max;
    ok = page_visible(ui.page);
    lane(1); turn(EN_K1, 1); turn(EN_K2, -13);          /* PAD 2: 1 of 3 */
    go(t, 0, 24);
    ok &= at_[1] == (every(1, 3) & 0xFFFFFFu);
    seq_start();
    for (i = 0; i < STEP / 2u / CTL; i++) events_block(CTL);
    ok &= ring_on[3] == 2u;
    halt();
    for (i = 0; i < NVOICE; i++)
        ok &= !(t->v[i].active && t->v[i].gate);
    ok &= !ring_on[3];
    bad += check("a sample grid's lanes too; STOP: nothing left sounding", ok);

    t = kit();                                          /* (0.9.5, Jason's) SEQ TOOLS' lane row on the pads */
    set_engine_of(t, ENGI_SAMPLE);
    for (i = 0; i < 40u; i++) events_block(CTL), frame();
    grid_hit(t, 0, 0, 1); grid_hit(t, 1, 0, 1);         /* PAD 1 on 1 2 (2 loud), PAD 3 on 4 by its key's note */
    grid_acc(t, 1, 0, 1);
    t->step[3] = (step_t){{SAMPLE_LANE_NOTE[2]}, 1, ST_NOTE, 0, 100};
    btn_down(B_SEQ); frame();
    ok = tl_cell(t, TL_LCLR) && tl_cell(t, TL_LREV) && tl_cell(t, TL_LFILL) && !tl_cell(t, TL_NEW);
    key_down(black(2)); frame(); key_up(black(2)); frame();
    ok &= ui.lane == 2u;
    tool(9);                                          /* A4: REVERSE */
    ok &= ring(2) == 1u << 12 && ring(0) == 3u && msg_is("PAD 3 REVERSED");
    tool(10);                                         /* B4: FILL */
    ok &= ring(2) == 0xFFFFu && ring(0) == 3u && msg_is("PAD 3 EVERY STEP");
    tool(8);                                          /* G4: CLEAR */
    ok &= !ring(2) && ring(0) == 3u && msg_is("PAD 3 CLEARED");
    key_down(black(0)); frame(); key_up(black(0)); frame();
    tool(9);
    ok &= ring(0) == (1u << 14 | 1u << 15) && (grid_accents(t, &t->step[14]) & 1u) && !(grid_accents(t, &t->step[15]) & 1u);
    btn_up(B_SEQ); frame();
    bad += check("SEQ TOOLS on the pads: black keys the pad, CLEAR, REVERSE (its accents along), FILL; the others stay", ok);
    printf(bad ? "euclid: %d FAILED\n" : "euclid: all passed\n", bad);
    return bad != 0;
}
