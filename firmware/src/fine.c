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
static int32_t scale_snap(const track_t *t, int32_t n);
static void fm1_irq_off(void);
static void fm1_irq_on(void);
static uint32_t dir_now(const track_t *t);
static int dir_open(uint32_t d);
static uint32_t seq_after(uint32_t d, uint32_t i, uint32_t down, uint32_t len);
static uint32_t step_samples(const track_t *t, uint32_t period, uint32_t idx);

/* a record's room for n entries beside m motion events (bank.c: its 64 places of 4 bytes) */
static int fine_room(uint32_t m, uint32_t n) { return !n || m * 4u + 3u * n + 1u <= MOTION_MAX * 4u; }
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
        trk_note_off(t, fine_v[k][v].note);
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
static __attribute__((noinline)) void fine_stop(track_t *t)
{
    uint32_t v;
    for (v = 0; v < FINE_VOICES; v++)
        fine_end(t, v);
}
static __attribute__((noinline)) void fine_tick(track_t *t, uint32_t n)
{
    uint32_t v, k = trk_index(t);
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
            trk_note_on(t, fine_v[k][v].note, fine_v[k][v].vel);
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
    uint32_t i, k = trk_index(t), v, m = 0, x, many, ties = step_ties(s), sz, off, vel;
    int32_t first, at;
    if (!fine_step_on(t, s))
        return 0;
    first = fine_first(t, f);
    sz = step_samples(t, period, f) / 64u;
    vel = (s->flags & SF_ACCENT) ? 127u : s->vel ? s->vel : 96u;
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
        fine_v[k][v].vel = (uint8_t)vel;
        fine_v[k][v].on = (uint32_t)at * sz;
        fine_v[k][v].off = off;
        fine_v[k][v].st = 1;
        fine_live[k]++;
        if (!at) {
            fine_cut(t, x);
            trk_note_on(t, x, vel);
            fine_v[k][v].st = 2;
        }
    }
    return m;
}
