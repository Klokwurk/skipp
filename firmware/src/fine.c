/* SPDX-License-Identifier: GPL-3.0-only */
/* (Skipp, Jason's) Notes of a chord with a START or a LENGTH of their own (core.h fine_t). A step has one NUDGE and one
 * GATE, a TIE one end, so before this a note picked out of a chord on NOTES moved and stretched by whole steps only. The
 * entries of each track are beside its steps and go where the pattern goes: the bank (bank.c bk_fine_put), the staged
 * one (launch.c), an undo copy. An entry whose note isn't there any more is dropped by the main loop (fine_tidy).
 * They count on a step of a POLY track with notes and no hits, played once (no RATCH, no FLAM).
 *
 * Playing: the step fires at its earliest note's start (seq.c step_nudge, fine_first); the notes that start later or end
 * on their own are taken out of seq_step's (fine_step) and played from here: each waits, sounds and ends by its own two
 * counts (fine_tick, a block at a time as NUDGE and GATE are). Its length is counted when it starts, over the steps it
 * goes on, in the direction the track goes; its ties in them start nothing (a tied note seq_step doesn't hold is silent).
 * In .bss, not the pool: that keeps its 8 KB spare (tools/build.py). Included by seq.c */
#define FINE_VOICES 8u                                 /* a track's notes waiting or sounding here */
#define FINE_NO_Q 999                                  /* fine_step: no QNT SEQ */
static fine_t fine[NTRK];
static struct { uint32_t on, off; uint8_t note, vel, st; } fine_v[NTRK][FINE_VOICES];   /* st 0 free, 1 waits, 2 sounds */
static uint8_t fine_live[NTRK];   /* how many of them */
static const fine_t FINE_NONE = {0};
static void trk_note_on(track_t *t, uint32_t note, uint32_t vel);
static void trk_note_off(track_t *t, uint32_t note);
static int sch_step(const track_t *t, const step_t *s);   /* (chord.c, STEPS: a step's note as a chord) */
static void sch_on(track_t *t, uint32_t note, uint32_t vel, uint32_t ch);
static void sch_off(track_t *t, uint32_t note);
static int32_t scale_snap(const track_t *t, int32_t n);
static void fm1_irq_off(void);
static void fm1_irq_on(void);
static uint32_t dir_now(const track_t *t);
static int dir_open(uint32_t d);
static uint32_t seq_after(uint32_t d, uint32_t i, uint32_t down, uint32_t len);
static uint32_t step_samples(const track_t *t, uint32_t period, uint32_t idx);
static int rec_put(track_t *t, step_t *s, uint32_t note, uint32_t vel);
static uint32_t motion_count(const track_t *t);

/* the lanes of f with a length of their own, bit l */
static __attribute__((noinline)) uint32_t ring_mask(const fine_t *f)
{
    uint32_t l, m = 0;
    for (l = 0; l < NLANE; l++)
        m |= (uint32_t)(f->len[l] != 0u) << l;
    return m;
}
/* n entries' bytes in a record (rings: lanes with a length too), their room beside m motion events (bank.c: its 64 places
 * of 4 bytes) */
static uint32_t fine_size(uint32_t n, uint32_t rings) { return n || rings ? 3u * n + (rings ? NLANE : 0u) + 1u : 0u; }
static int fine_room(uint32_t m, uint32_t n, uint32_t rings) { return m * 4u + fine_size(n, rings) <= MOTION_MAX * 4u; }
static fine_note_t *fine_in(fine_t *f, uint32_t i, uint32_t p)
{
    uint32_t j;
    for (j = 0; j < f->n; j++)
        if (f->e[j].step == i && f->e[j].note == p)
            return &f->e[j];
    return 0;
}
static fine_note_t *fine_at(const track_t *t, uint32_t i, uint32_t p) { return fine_in(&fine[trk_index(t)], i, p); }
static void fine_drop(fine_t *f, uint32_t j) { f->e[j] = f->e[--f->n]; }
/* the note of pitch p at step i is the one of pitch q at step d now (one already there goes: its note did) */
static void fine_move(fine_t *f, uint32_t i, uint32_t p, uint32_t d, uint32_t q)
{
    fine_note_t *e = fine_in(f, i, p);
    if (e) {
        e->step = (uint8_t)(d | 128u);                 /* (marked: not moved twice; fine_put) */
        e->note = (uint8_t)q;
    }
}
/* f, its moves done, as track t's */
static void fine_put(track_t *t, fine_t *f)
{
    uint32_t i, j;
    for (i = 0; i < f->n; i++)                         /* (an entry a moved one came onto: gone) */
        for (j = 0; (f->e[i].step & 128u) && j < f->n; j++)
            if (f->e[j].step == (f->e[i].step & 127u) && f->e[j].note == f->e[i].note)
                f->e[j].start = 0, f->e[j].end = 0;
    for (i = 0; i < f->n;) {
        f->e[i].step &= 127u;
        if (!f->e[i].start && !f->e[i].end)
            fine_drop(f, i);
        else
            i++;
    }
    fm1_irq_off();
    fine[trk_index(t)] = *f;
    fm1_irq_on();
}
static void fine_swap(fine_t *a, fine_t *b)
{
    fine_t f = *a;
    *a = *b;
    *b = f;
}
/* steps x0 .. x1 - 1 moved: step x0 + i to to[i] (rotations, REVERSE) */
static void fine_steps(track_t *t, uint32_t x0, uint32_t x1, const uint8_t *to)
{
    fine_t *f = &fine[trk_index(t)];
    uint32_t j;
    fm1_irq_off();
    for (j = 0; j < f->n; j++)
        if (f->e[j].step >= x0 && f->e[j].step < x1)
            f->e[j].step = to[f->e[j].step - x0];
    fm1_irq_on();
}
/* DOUBLE: the entries of steps 0 .. len - 1 once more len on, below nl (as many as fit) */
static void fine_double(track_t *t, uint32_t len, uint32_t nl)
{
    fine_t f = fine[trk_index(t)];
    uint32_t j, n;
    for (j = 0; j < f.n;)
        if (f.e[j].step >= len)
            fine_drop(&f, j);
        else
            j++;
    for (n = f.n, j = 0; j < n && f.n < FINE_N; j++)
        if (f.e[j].step + len < nl) {
            f.e[f.n] = f.e[j];
            f.e[f.n++].step = (uint8_t)(f.e[j].step + len);
        }
    fine_put(t, &f);
}
/* a note starts at step i with pitch p */
static int fine_starts(const track_t *t, uint32_t i, uint32_t p)
{
    const step_t *s = &t->step[i];
    uint32_t k;
    for (k = 0; s->time != ST_TIE && k < s->n && k < 4u; k++)
        if (s->note[k] == p)
            return !((step_ties(s) >> k) & 1u);
    return 0;
}
/* the main loop: entries whose note is gone, or that say nothing, dropped */
static void fine_tidy(track_t *t)
{
    fine_t *f = &fine[trk_index(t)];
    uint32_t j;
    if (!f->n)
        return;
    fm1_irq_off();
    for (j = 0; j < f->n;)
        if ((!f->e[j].start && !f->e[j].end) || !fine_starts(t, f->e[j].step, f->e[j].note))
            fine_drop(f, j);
        else
            j++;
    fm1_irq_on();
}

/* ---- playing (the audio ISR) ---- */
static int fine_step_on(const track_t *t, const step_t *s)
{
    return s->time == ST_NOTE && s->n && !s->hit && step_rflam(s) == 1u && !t->p[P_VOICE] && !ENGINES[t->engine]->oneshot;
}
/* (0.9.6) FREE: the note recorded into step i, with others starting there, keeps where it was played, at 64ths from the
 * step (fine_t's room: past it the others' time). The caller keeps the ISR out, or is it */
static void fine_rec(track_t *t, uint32_t i, uint32_t p, int32_t at)
{
    fine_t *f = &fine[trk_index(t)];
    fine_note_t *e = fine_in(f, i, p);
    int32_t v = at - t->step[i].nudge;
    if (!e) {
        if (!v || f->n >= FINE_N || !fine_room(motion_count(t), f->n + 1u, ring_mask(f)))
            return;
        e = &f->e[f->n++];
        *e = (fine_note_t){0};
        e->step = (uint8_t)i;
        e->note = (uint8_t)p;
    }
    e->start = (int8_t)(v < -FINE_FAR ? -FINE_FAR : v > FINE_FAR ? FINE_FAR : v);
}
/* where the note of pitch p at step i starts, 64ths from the step (its step's NUDGE, its own) */
static int32_t fine_start(const track_t *t, uint32_t i, uint32_t p)
{
    const fine_note_t *e = fine_at(t, i, p);
    int32_t v = t->step[i].nudge + (e ? e->start : 0);
    return v < -FINE_FAR ? -FINE_FAR : v > FINE_FAR ? FINE_FAR : v;
}
/* .. the first of step i's: when the step fires */
static __attribute__((noinline)) int32_t fine_first(const track_t *t, uint32_t i)
{
    const step_t *s = &t->step[i];
    uint32_t k, ties = step_ties(s);
    int32_t v, m = 127;
    for (k = 0; fine_step_on(t, s) && k < s->n && k < 4u; k++)
        if (!((ties >> k) & 1u) && (v = fine_start(t, i, s->note[k])) < m)
            m = v;
    return m == 127 ? s->nudge : m;
}
static void fine_end(track_t *t, uint32_t v)           /* place v free, its note ended */
{
    uint32_t k = trk_index(t);
    if (fine_v[k][v].st == 2u)
        sch_off(t, fine_v[k][v].note);
    if (fine_v[k][v].st)
        fine_live[k]--;
    fine_v[k][v].st = 0;
}
static __attribute__((noinline)) void fine_cut(track_t *t, uint32_t note)   /* note starts again elsewhere */
{
    uint32_t v;
    for (v = 0; v < FINE_VOICES; v++)
        if (fine_v[trk_index(t)][v].st == 2u && fine_v[trk_index(t)][v].note == note)
            fine_end(t, v);
}
/* ---- the lanes with a length of their own ---- */
/* Their hits are the first len of the lane's in the steps; they go round forward whatever the track's DIR, a step with
 * each of the track's (its DIV and SWING), from PLAY or from where the pattern came in. A step's CHANCE, velocity and
 * accent count; NUDGE, RATCH, conditions and locks are the pattern's steps'. seq_step passes these lanes over */
static uint32_t ring_cnt[NTRK];                        /* steps since then; ~0: the first is next */
static uint32_t ring_off[NTRK];                        /* what sounds of them (ring_on, bit l) ends after this */
static uint8_t ring_on[NTRK], ring_skip[NTRK];         /* ring_skip: recorded ahead into their next step, heard already */
static const uint8_t *grid_lane_notes(const track_t *t);
static int drum_track(const track_t *t);
static int sample_grid_track(const track_t *t);
static uint32_t step_chance(const step_t *s);
static int ring_track(const track_t *t) { return drum_track(t) || sample_grid_track(t); }
static uint32_t ring_lanes(const track_t *t) { return ring_track(t) ? ring_mask(&fine[trk_index(t)]) : 0u; }
/* a lane's steps: its own length, or the pattern's */
static uint32_t ring_len(const track_t *t, uint32_t l)
{
    uint32_t n = fine[trk_index(t)].len[l % NLANE];
    return n ? n : t->p[P_SLEN] > 0 ? (uint32_t)t->p[P_SLEN] : 1u;
}
/* the step of lane l playing (NSTEP: none) */
static uint32_t ring_pos(const track_t *t, uint32_t l)
{
    uint32_t c = ring_cnt[trk_index(t)];
    if (!song.playing)
        return NSTEP;
    if (!fine[trk_index(t)].len[l % NLANE])
        return t->seq_idx;
    return c == ~0u ? NSTEP : c % ring_len(t, l);
}
static __attribute__((noinline)) void ring_end(track_t *t)
{
    uint32_t l, k = trk_index(t), on = ring_on[k];
    const uint8_t *nn = grid_lane_notes(t);
    ring_on[k] = 0;
    for (l = 0; l < NLANE; l++)
        if ((on >> l) & 1u)
            trk_note_off(t, nn[l]);
}
static uint32_t step_second(const step_t *s)           /* the lanes whose second sound is in step s (eng_drum.c), bit l */
{
    uint32_t i, m = 0;
    for (i = 0; s->time == ST_NOTE && i < s->n && i < 4u; i++)
        m |= 1u << drum_second_lane(s->note[i]);
    return m & ((1u << NLANE) - 1u);
}
/* the track goes on a step (seq_tick); sil: its place in the PLAY ORDER is muted */
static __attribute__((noinline)) void ring_step(track_t *t, uint32_t period, uint32_t sil)
{
    uint32_t k = trk_index(t), l, c = ++ring_cnt[k], m = ring_lanes(t), skip = ring_skip[k], on = 0;
    const uint8_t *nn = grid_lane_notes(t);
    ring_skip[k] = 0;
    if (sil || !m) {
        ring_end(t);
        return;
    }
    for (l = 0; l < NLANE; l++) {
        const step_t *s = &t->step[c % ring_len(t, l) % NSTEP];
        uint32_t two = drum_track(t) ? step_second(s) >> l & 1u : 0u;
        if (!((m >> l) & 1u) || s->time != ST_NOTE || !(((s->hit >> l) & 1u) | two) || ((skip >> l) & 1u))
            continue;
        if (step_chance(s) < 100u && rng() % 100u >= step_chance(s))
            continue;
        if (!on)
            ring_end(t);
        on |= 1u << l;
        trk_note_on(t, two ? DRUM_LANE_NOTE2[l] : nn[l], (s->flags & SF_ACCENT) || ((s->acc >> l) & 1u) ? 127u : s->vel ? s->vel : 96u);
    }
    if (on) {
        ring_on[k] = (uint8_t)on;
        ring_off[k] = period * (uint32_t)t->p[P_SGATE] / 128u;
    }
}
/* a drum note played while recording: into its lane's own round (rec_note), the next step past the middle of this one
 * (late). 0: not on such a lane */
static __attribute__((noinline)) int ring_rec(track_t *t, uint32_t note, uint32_t vel, uint32_t late)
{
    uint32_t k = trk_index(t), l, c = ring_cnt[k] + late, m = ring_lanes(t);
    const uint8_t *nn = grid_lane_notes(t);
    for (l = 0; l < NLANE && nn[l] != note && !(drum_track(t) && DRUM_LANE_NOTE2[l] == note); l++)
        ;
    if (l == NLANE || !((m >> l) & 1u))
        return 0;
    (void)rec_put(t, &t->step[c == ~0u ? 0u : c % ring_len(t, l) % NSTEP], note, vel);
    if (late)
        ring_skip[k] |= (uint8_t)(1u << l);
    return 1;
}
/* the main loop: lanes m (those) of steps to as from has them (a tool or a take went by the pattern's LEN) */
static void ring_keep(const track_t *t, uint32_t m, step_t *to, const step_t *from)
{
    uint32_t i, j, n, two = drum_track(t) ? m : 0u;   /* (two: their second sounds, notes) */
    for (i = 0; m && i < NSTEP; i++) {
        uint32_t h = from[i].time == ST_NOTE ? from[i].hit & m : 0u;
        if (to[i].time != ST_NOTE) {
            if (!h && !(step_second(&from[i]) & two))
                continue;
            to[i] = (step_t){{0}, 0, ST_NOTE};
        }
        to[i].hit = (uint8_t)((to[i].hit & ~m) | h);
        if (to[i].hit)                                 /* (without hits: acc holds a chord's ties) */
            to[i].acc = (uint8_t)((to[i].acc & ~m) | (from[i].acc & h));
        for (n = j = 0; j < to[i].n && j < 4u; j++)    /* (0.9.6) */
            if (!((two >> drum_second_lane(to[i].note[j])) & 1u))
                to[i].note[n++] = to[i].note[j];
        for (j = 0; from[i].time == ST_NOTE && j < from[i].n && n < 4u; j++)
            if ((two >> drum_second_lane(from[i].note[j])) & 1u)
                to[i].note[n++] = from[i].note[j];
        to[i].n = (uint8_t)n;
        if (!to[i].hit && !to[i].n)
            to[i] = (step_t){{0}, 0, ST_REST};
    }
}

static __attribute__((noinline)) void fine_stop(track_t *t)
{
    uint32_t v;
    ring_end(t);
    for (v = 0; v < FINE_VOICES; v++)
        fine_end(t, v);
}
static __attribute__((noinline)) void fine_tick(track_t *t, uint32_t n)
{
    uint32_t v, k = trk_index(t);
    ring_off[k] = ring_off[k] > n ? ring_off[k] - n : 0u;
    if (ring_on[k] && !ring_off[k])
        ring_end(t);
    for (v = 0; v < FINE_VOICES; v++) {
        uint32_t s = fine_v[k][v].st;
        if (!s)
            continue;
        fine_v[k][v].off = fine_v[k][v].off > n ? fine_v[k][v].off - n : 0u;
        if (s == 1u && fine_v[k][v].on > n) {
            fine_v[k][v].on -= n;
        } else if (!fine_v[k][v].off) {
            fine_end(t, v);
        } else if (s == 1u) {
            fine_cut(t, fine_v[k][v].note);
            sch_on(t, fine_v[k][v].note, fine_v[k][v].vel & 127u, fine_v[k][v].vel & 128u);
            fine_v[k][v].st = 2;
        }
    }
}
/* how long the note of pitch p at step i sounds, from the step on the grid (samples): the steps it goes on, its end */
static uint32_t fine_len(const track_t *t, uint32_t i, uint32_t p, uint32_t period, uint32_t gate, uint32_t end, uint32_t *many)
{
    uint32_t len = t->p[P_SLEN] ? (uint32_t)t->p[P_SLEN] : 1u, d = dir_now(t), sum = 0, at = i, was = i, n, nx, k, one;
    for (n = 1; song.playing && !dir_open(d) && n < 2u * NSTEP; n++, was = at, at = nx) {
        const step_t *s;
        nx = seq_after(d, at, at < was, len) % len;
        s = &t->step[nx];
        for (k = 0; s->time != ST_TIE && k < s->n && k < 4u && !(s->note[k] == p && ((step_ties(s) >> k) & 1u)); k++)
            ;
        if (s->time != ST_TIE && (k == s->n || k == 4u))
            break;
        sum += step_samples(t, period, at);
    }
    *many = n > 1u;
    one = step_samples(t, period, at);
    if (!end && n > 1u && t->step[at].time == ST_TIE && t->step[at].nudge)
        end = tie_frac(&t->step[at]);                  /* (its TIE's end, the chord's) */
    if (end)
        return sum + (end >= 64u ? one : one / 64u * end);
    gate = n > 1u ? gate + period / 2u : gate;
    return sum + (gate < one ? gate : one);
}
/* step f plays now (seq_step; skip: its notes that sound already, recorded; q: QNT SEQ's transpose, FINE_NO_Q none):
 * the notes with a start or an end of their own from here; which (bit k: note k) */
static __attribute__((noinline)) uint32_t fine_step(track_t *t, uint32_t f, uint32_t period, uint32_t gate, uint32_t skip, int32_t q)
{
    const step_t *s = &t->step[f % NSTEP];
    uint32_t i, k = trk_index(t), v, m = 0, x, many, ties = step_ties(s), sz, off, vel, ch;
    int32_t first, at;
    if (!fine_step_on(t, s))
        return 0;
    first = fine_first(t, f);
    sz = step_samples(t, period, f) / 64u;
    vel = (s->flags & SF_ACCENT) ? 127u : s->vel ? s->vel : 96u;
    ch = sch_step(t, s) ? 128u : 0u;
    for (i = 0; i < s->n && i < 4u; i++) {
        const fine_note_t *e = fine_at(t, f, s->note[i]);
        at = fine_start(t, f, s->note[i]) - first;     /* (after the step's firing) */
        if (((ties | skip) >> i) & 1u || (!at && !(e && e->end)))
            continue;
        m |= 1u << i;
        off = fine_len(t, f, s->note[i], period, gate, e && song.playing ? e->end : 0u, &many);
        /* (one step long: from its own start; longer: to where it ends on the grid) */
        off = many ? off - (uint32_t)(first * (int32_t)sz) : off + (uint32_t)at * sz;
        x = q == FINE_NO_Q ? s->note[i] : (uint32_t)clamp(scale_snap(t, (int32_t)s->note[i] + q), 0, 127);
        for (v = 0; v < FINE_VOICES && fine_v[k][v].st; v++)
            ;
        if (v == FINE_VOICES)                          /* (all in use: the one that ends first) */
            for (v = 0, many = 1; many < FINE_VOICES; many++)
                v = fine_v[k][many].off < fine_v[k][v].off ? many : v;
        fine_end(t, v);
        fine_v[k][v].note = (uint8_t)x;
        fine_v[k][v].vel = (uint8_t)(vel | ch);     /* (bit 7: with its chord) */
        fine_v[k][v].on = (uint32_t)at * sz;
        fine_v[k][v].off = off;
        fine_v[k][v].st = 1;
        fine_live[k]++;
        if (!at) {
            fine_cut(t, x);
            sch_on(t, x, vel, ch);
            fine_v[k][v].st = 2;
        }
    }
    return m;
}
