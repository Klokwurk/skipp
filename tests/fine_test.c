/* SPDX-License-Identifier: GPL-3.0-only */
/* Skipp 0.9.2: notes of a chord with a START and LENGTH of their own (fine.c), on the real sources: how they play (to the
 * block), what NOTES' knobs write, where the entries go (PITCH, moves, copy, tools, undo, the pattern bank, a launch), and
 * that a pattern without any plays and packs byte for byte as before. Built and run by tests/run_tests.sh. */
#define UI_TEST_NO_MAIN 1
#include "ui_test.c"

static uint32_t STEP;                                   /* a 1/16's samples */
static track_t *chord3(void)                            /* T1: C4 E4 G4 at step 5 of 16, 1/16, 120 BPM, GATE 50 % */
{
    track_t *t;
    ui_power_on();
    sel_set(0);
    t = &trk[0];
    track_defaults_steps(t);
    motion_clear(t);
    fine[0].n = 0;
    t->p[P_SLEN] = 16; t->p[P_SDIV] = 2; t->p[P_SGATE] = 64; t->p[P_SSWING] = 0; t->p[P_VOICE] = V_POLY; t->p[P_DIR] = 0;
    t->p[P_SCALE] = 0; t->p[P_ROOT] = 0; t->p[P_TRANS] = 0; t->p[P_CHRD] = 0; t->p[P_QUANT] = 0;
    song.g[G_SWING] = 0;
    song.g[G_BPM] = 120;
    t->step[4] = (step_t){.note = {60, 64, 67}, .n = 3, .time = ST_NOTE, .vel = 100};
    while (cur_page()->graph != GR_ROLL || ui.home) { open_family(FAM_SEQ); frame(); }
    cursor_set(4); frame();
    STEP = div_samples(2);
    return t;
}
static int gated(const track_t *t, uint32_t p)
{
    uint32_t i;
    for (i = 0; i < NVOICE; i++)
        if (t->v[i].active && t->v[i].gate && t->v[i].note == p)
            return 1;
    return 0;
}
/* from PLAY, `steps` steps: note p's first start and end after it, in 64ths of a step from step `from`'s line (rounded) */
static int32_t on64[128], off64[128];
static uint32_t ons[128];
static void run(track_t *t, uint32_t steps, uint32_t from)
{
    uint32_t n, p, was[128] = {0};
    for (p = 0; p < 128u; p++)
        on64[p] = off64[p] = -999, ons[p] = 0;
    seq_start();
    for (n = 0; n < steps * STEP; n += CTL) {
        events_block(CTL);
        for (p = 24; p < 120u; p++) {
            int32_t at = ((int32_t)n - (int32_t)(from * STEP)) * 64 / (int32_t)STEP;
            uint32_t g = (uint32_t)gated(t, p);
            if (g && !was[p] && !ons[p]++)
                on64[p] = at;
            if (!g && was[p] && off64[p] == -999)
                off64[p] = at;
            was[p] = g;
        }
    }
    seq_stop();
    events_block(CTL);
}
static int near(int32_t a, int32_t b) { return a >= b - 1 && a <= b + 1; }
static int says(uint32_t p, int32_t on, int32_t off)
{
    if (near(on64[p], on) && near(off64[p], off))
        return 1;
    printf("     (note %u: %d..%d, not %d..%d)\n", p, on64[p], off64[p], on, off);
    return 0;
}
static void pick(uint32_t k) { key_down(k); host_notes |= 1u << k; frame(); key_up(k); frame(); }   /* 53 + k */
static void by(uint32_t slot, int32_t idx) { nsel.mv[slot] = (int8_t)(idx - MOVE_STEP); }
static void kn(uint32_t role, int32_t s)                /* |s| detents, one by one (START moves once a turn) */
{
    for (; s; s -= s > 0 ? 1 : -1) {
        memset(ui.enc_t, 0, sizeof ui.enc_t);
        turn(role, s > 0 ? 1 : -1);
    }
}
static int silent(const track_t *t)
{
    uint32_t p, n = 0;
    for (p = 0; p < 128u; p++) n += (uint32_t)gated(t, p);
    return !n && !fine_live[trk_index(t)];
}

int main(void)
{
    int bad = 0, ok;
    track_t *t = chord3();
    step_t was[NSTEP];
    uint8_t r0[BK_REC], r1[BK_REC];
    uint32_t i;
    memcpy(was, t->step, sizeof was);
    run(t, 8, 4);
    ok = says(60, 0, 32) && says(64, 0, 32) && says(67, 0, 32) && silent(t);
    bad += check("a chord without entries: together, at its GATE", ok);

    pick(11);                                           /* E4 picked */
    by(0, 1);                                           /* START BY 1/16: 4 64ths */
    kn(EN_K2, 3);
    ok = nsel.picked && fine[0].n == 1u && fine_start(t, 4, 64) == 12 && !fine_start(t, 4, 60) && !memcmp(was, t->step, sizeof was);
    run(t, 8, 4);
    ok &= says(60, 0, 32) && says(67, 0, 32) && says(64, 12, 44) && silent(t);
    bad += check("one note picked, START +12/64: it alone starts later, as long as it was; the steps untouched", ok);
    undo_step(0);
    ok = !fine[0].n;
    undo_step(1);
    ok &= fine[0].n == 1u;
    bad += check("  one undo for the run of turns; redo", ok);
    kn(EN_K2, -6);                                      /* 12 - 24 = -12 */
    run(t, 8, 4);
    ok = fine_start(t, 4, 64) == -12 && says(64, -12, 20) && says(60, 0, 32) && says(67, 0, 32);
    bad += check("  earlier than its step: before the others", ok);

    t = chord3();
    pick(11);
    by(1, 1);                                           /* LENGTH BY 1/16 */
    kn(EN_K3, -3);                                      /* 32 -> 20 */
    ok = fine[0].n == 1u && fine[0].e[0].end == 20u && len64_get(t, 4) == 20 && !motion.count;
    run(t, 8, 4);
    ok &= says(64, 0, 20) && says(60, 0, 32) && says(67, 0, 32);
    bad += check("LENGTH of one note under a step: it alone, no lock on the step's GATE", ok);
    kn(EN_K3, 19);                                      /* 96: a step and a half */
    ok = len64_get(t, 4) == 96 && note_span(t, 4, 1) == 2u && note_span(t, 4, 0) == 1u;
    run(t, 8, 4);
    ok &= says(64, 0, 96) && says(60, 0, 32) && says(67, 0, 32) && ons[64] == 1u;
    bad += check("  past a step: 1.5 STEPS, one note on", ok);
    by(0, 1); kn(EN_K2, 2);
    run(t, 8, 4);
    ok = says(64, 8, 96) && says(60, 0, 32);
    bad += check("  its START then: later, its end where it was", ok);

    t = chord3();                                       /* a chord of 2.5 steps, one note cut to 1.25 */
    by(1, 1);
    kn(EN_K3, 32);
    ok = !fine[0].n && len64_get(t, 4) == 160;
    run(t, 8, 4);
    ok &= says(60, 0, 160) && says(64, 0, 160) && says(67, 0, 160);
    pick(14);
    kn(EN_K3, -20);
    run(t, 8, 4);
    ok &= says(67, 0, 80) && says(60, 0, 160) && says(64, 0, 160) && ons[60] == 1u && silent(t);
    bad += check("one note of a long chord shortened: the others end where they did (a TIE's own end kept)", ok);
    nsel.picked = 0; memset(nsel.vp, 0, sizeof nsel.vp);
    kn(EN_K3, 1);
    ok = !fine[0].n && note_span(t, 4, 0) == note_span(t, 4, 2);
    run(t, 8, 4);
    ok &= off64[60] == off64[67] && off64[60] == off64[64];
    bad += check("  LENGTH with none picked: all of them alike again", ok);

    t = chord3();
    pick(7);
    by(0, 4);                                           /* 1/2 */
    kn(EN_K2, 3);                                       /* 96: step 6 and a half: +32 -> step 7, -32 */
    ok = t->step[4].n == 2u && note_at(&t->step[6], 60) >= 0 && fine_start(t, 6, 60) == -32;
    run(t, 10, 4);
    ok &= says(60, 96, 128) && says(64, 0, 32);
    bad += check("START past the half of a step: into the step there, as fine", ok);

    t = chord3();
    pick(11); by(0, 1); kn(EN_K2, 2);
    kn(EN_K1, 1);                                       /* E4 -> F4 */
    ok = fine[0].n == 1u && fine_start(t, 4, 65) == 8 && fine_start(t, 4, 64) == 0;
    nsel.picked = 0; memset(nsel.vp, 0, sizeof nsel.vp);
    by(0, 5); kn(EN_K2, 1);                             /* all of it a step later */
    ok &= t->step[5].n == 3u && fine[0].n == 1u && fine_start(t, 5, 65) == 8;
    by(0, 1); kn(EN_K2, 1);
    ok &= t->step[5].nudge == 4 && fine_start(t, 5, 65) == 12 && fine_start(t, 5, 60) == 4;
    bad += check("PITCH, a step, a NUDGE of the whole chord: its own start along", ok);
    sel_copy(t); cursor_set(10); sel_paste(t); frame();
    ok = fine[0].n == 2u && fine_start(t, 10, 65) == 12 && fine_start(t, 10, 60) == 4;
    tl_do(t, TL_RIGHT, 0); frame();
    ok &= fine_start(t, 11, 65) == 12 && fine_start(t, 6, 65) == 12 && fine[0].n == 2u;
    tl_do(t, TL_REV, 0); frame();
    ok &= fine_start(t, 4, 65) == 12 && fine_start(t, 9, 65) == 12 && fine[0].n == 2u;
    tl_do(t, TL_DOUBLE, 0); frame();
    ok &= fine_start(t, 20, 65) == 12 && fine_start(t, 25, 65) == 12 && fine[0].n == 4u;
    bad += check("  copy and paste, SHIFT, REVERSE, DOUBLE too", ok);
    cursor_set(4); chord_note(65); frame();
    ok = fine[0].n == 3u && !fine_at(t, 4, 65);
    chord_note(65); frame();
    ok &= fine_start(t, 4, 65) == t->step[4].nudge;
    bad += check("  the note taken out: its entry goes; in again: plain", ok);

    {   /* the bank: a pattern and back, the record's size, one without entries as before */
        step_t st[NSTEP];
        motion_store_t ms;
        fine_t f0, f1;
        int16_t v[5];
        t = chord3();
        ok = bk_pack(r0, t);
        for (i = BK_MOT; i < BK_REC; i++)
            ok &= !r0[i];
        bad += check("a pattern without entries packs as before (its last 256 bytes 0)", ok);
        pick(11); by(0, 1); kn(EN_K2, 3); by(1, 1); kn(EN_K3, -3);
        (void)motion_set_lock(t, 4, P_REV, 33);
        ok = bk_pack(r1, t) && !memcmp(r0, r1, 7) && !memcmp(r0 + 8, r1 + 8, BK_MOT - 8u) && r1[0] == r0[0];
        f0 = fine[0];
        bank_put(0, 3, 0);
        bank_put(0, 0, 0);                              /* (the one in hand now: kept as it is when 3 loads) */
        fine[0].n = 0;
        ok &= !ent_go(0, 3) && fine[0].n == 1u && !memcmp(&fine[0].e[0], &f0.e[0], sizeof f0.e[0]) && motion.count == 1u;
        ok &= !pat_decode(t, trk_pat(0), st, v, &ms, &f1) && f1.n == 1u;
        bad += check("SAVE and LOAD of a pattern: the entry back beside its lock; its steps' bytes as older firmware reads", ok);
        run(t, 8, 4);
        ok = says(64, 12, 32) && says(60, 0, 32);
        bad += check("  and it plays so", ok);
        ok = !project_save_as(1, 0);                    /* a project: saved, all of it cleared, loaded */
        (void)ent_go(0, 0);
        fine[0].n = 0;
        track_defaults_steps(t);
        project_load(1);
        ok &= fine[0].n == 1u && !memcmp(&fine[0].e[0], &f0.e[0], sizeof f0.e[0]) && t->step[4].n == 3u;
        bad += check("  a project saved and loaded: there", ok);
        for (ok = 1, i = 0; i < FINE_N + 4u; i++)       /* room: FINE_N at most; automation and they share the record */
            fine_set(t, &f1, 16u + i, 60, 5, 0);
        ok &= f1.n == FINE_N && str_eq(ui.msg, "FINE NOTES FULL") && fine_room(39, FINE_N, 0) && !fine_room(40, FINE_N, 0) &&
              fine_room(MOTION_MAX, 0, 0) && !fine_room(MOTION_MAX, 1, 0);
        bad += check("  32 a pattern at most, less when it is full of automation: said", ok);
        for (i = 0; i < FINE_N; i++) {                  /* a full one through the record */
            st[i] = (step_t){.note = {60, 62}, .n = 2, .time = ST_NOTE};
            f1.e[i] = (fine_note_t){(uint8_t)i, (uint8_t)(60u + 2u * (i & 1u)), (int8_t)((int32_t)(i * 4u) - 63), (uint8_t)(i * 2u + 1u)};
        }
        memset(r0, 0, sizeof r0);
        r0[7] = 39;
        bk_fine_put(r0, st, &f1);
        bk_fine_get(&f0, st, r0);
        ok = f0.n == FINE_N && !memcmp(f0.e, f1.e, sizeof f0.e);
        r0[7] = MOTION_MAX;                             /* (a full motion's last byte is not a count) */
        r0[BK_REC - 1u] = 0xFF;
        bk_fine_get(&f0, st, r0);
        ok &= !f0.n;
        bad += check("  every entry through the record as it was", ok);
    }
    {   /* staged live: the swap takes them */
        t = chord3();
        pick(11); by(0, 1); kn(EN_K2, 4);
        bank_put(0, 0, 0); ent_go(0, 0);
        bank_put(0, 1, 0);
        nsel.picked = 0; memset(nsel.vp, 0, sizeof nsel.vp);
        (void)ent_go(0, 1);
        fine[0].n = 0; for (i = 0; i < 16u; i++) step_clear(&t->step[i]);
        t->step[0] = (step_t){.note = {50}, .n = 1, .time = ST_NOTE};
        seq_start();
        for (i = 0; i < 4u * STEP; i += CTL) events_block(CTL);
        ok = !bank_switch(0, 0) && launch_q[0].fine.n == 1u;
        for (i = 0; i < 16u * STEP; i += CTL) { events_block(CTL); }
        ok &= fine[0].n == 1u && fine_start(t, 4, 64) == 16;
        seq_stop(); events_block(CTL);
        bad += check("a variation launched live: its entries come in with it", ok && silent(t));
    }
    t = chord3();                                       /* stopped in the middle; other directions; RATCH */
    pick(11); by(0, 1); kn(EN_K2, 5); by(1, 5); kn(EN_K3, 3);
    seq_start();
    for (i = 0; i < 5u * STEP; i += CTL) events_block(CTL);
    ok = gated(t, 64);
    seq_stop(); events_block(CTL);
    bad += check("STOP with one sounding: silent", ok && silent(t));
    for (ok = 1, i = 0; i < DIR_N; i++) {
        t->p[P_DIR] = (int16_t)i;
        run(t, 40, 4);
        ok &= silent(t);
    }
    t->p[P_DIR] = 0;
    step_set_ratchet(&t->step[4], 3);
    run(t, 8, 4);
    ok &= silent(t) && near(on64[60], 0) && near(on64[64], 0) && t->step[4].n == 3u;
    bad += check("  every direction: none left hanging; a RATCH step plays as one", ok);
    printf(bad ? "fine: %d FAILED\n" : "fine: all passed\n", bad);
    return bad != 0;
}
