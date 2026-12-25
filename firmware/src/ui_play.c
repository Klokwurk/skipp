/* SPDX-License-Identifier: GPL-3.0-only */
/* (Skipp) What the selected track plays, for the header (ui_blocks.c): a note ("C#4"), a chord ("Cm7", over another
 * bass "C/E"; notes that make no chord Skiff names: the notes, "C D F#"), and on a track whose keys are no pitches what
 * they strike: a kit's lane ("KICK", with others at once "KICK +1"), a SLICE slice, a SAMPLE pad.
 * Read from the track's voices, so it follows whatever starts a note: keys, steps, MIDI IN, ARP, FOLLOW, QNT SEQ. It
 * changes when a voice starts or a held one moves (LEGATO), not as a chord's keys come up one by one, and stays
 * PLAY_HOLD_MS after the last note, so a pattern's rests don't make the header jump. Included by ui_draw.c */
#define PLAY_HOLD_MS 2000u
static struct {
    uint32_t age, t;                                 /* the newest voice named; when a note last sounded */
    uint16_t pc;                                     /* the notes named: their pitch classes, lowest, highest */
    uint8_t lo, hi, sel;
    char s[16];                                      /* what the header says ("": nothing) */
} play;

/* pitch classes pc over their lowest note lo -> b (16 bytes) */
static void play_notes(char *b, uint32_t pc, uint32_t lo)
{
    /* the chords chord_name says in full (bit i: i semitones above the root). Not the bare fifth: "C5" is a note */
    static const uint16_t FULL[] = {0x091, 0x089, 0x049, 0x111, 0x0A1, 0x085, 0x491, 0x891, 0x489, 0x449, 0x249,
                                    0x291, 0x289, 0x889, 0x411, 0x811, 0x409, 0x4A1, 0x485, 0x511};
    uint32_t i, j;
    if (!(pc & (pc - 1u))) {
        note_name(b, lo);
        return;
    }
    for (i = 0; i < 12u; i++) {                      /* the root: the lowest note if it can be */
        uint32_t r = (lo + i) % 12u, m = (pc >> r | pc << (12u - r)) & 0xFFFu;
        for (j = 0; j < sizeof FULL / sizeof FULL[0]; j++)
            if (m == FULL[j]) {
                chord_name(b, r, m);
                if (i) {
                    str_cpy(b + str_len(b), "/", 2);
                    str_cpy(b + str_len(b), N_NOTE[lo % 12u], 3);
                }
                return;
            }
    }
    for (i = j = 0, b[0] = 0; i < 12u && j < 4u; i++)
        if ((pc >> ((lo + i) % 12u)) & 1u) {
            if (j++)
                str_cpy(b + str_len(b), " ", 2);
            str_cpy(b + str_len(b), N_NOTE[(lo + i) % 12u], 3);
        }
}

/* what note strikes on track t, a kit (chord_kit) -> b */
static void play_struck(const track_t *t, char *b, uint32_t note)
{
    uint32_t i;
    const slc_src_t *s;
    if (ENGINES[eng_idx(t->eng_req)] == &ENG_SLICE) {
        s = slc_get(slc_src_of(t->p));
        i = s ? slc_count(s, (uint32_t)clamp(t->p[P_E1], 0, SLC_DIV_MAN)) : 0u;
        if (i) {
            str_cpy(b, "SLICE ", 16);
            fmt_int(b + 6, (int32_t)slc_note_slice(t->p, note, i) + 1);
            return;
        }
    }
#if FELUCCA_SAMPLER
    for (i = 0; i < 16u; i++)
        if (sample_grid_track(t) && note == 53u + SMP_PAD_KEYS[i]) {
            str_cpy(b, "PAD ", 16);
            fmt_int(b + 4, (int32_t)i + 1);
            return;
        }
#endif
    note_name(b, note);
}

/* once a header: play.s as the voices are now */
static const char *play_now(void)
{
    const track_t *t = TSEL;
    uint32_t i, l, pc = 0, lo = 127, hi = 0, lanes = 0, top = play.age, last = 0, moved = 0, n = 0;
    if (play.sel != song.sel) {                      /* another track: from its next note */
        play.sel = song.sel;
        play.s[0] = 0;
        for (i = 0; i < NVOICE; i++)
            top = (int32_t)(t->v[i].age - top) > 0 ? t->v[i].age : top;
        play.age = top;
        play.pc = 0;
    }
    for (i = 0; i < NVOICE; i++) {
        const voice_t *v = &t->v[i];
        uint32_t note = v->note & 127u;
        int fresh = (int32_t)(v->age - play.age) > 0;    /* started since the last look, perhaps over already */
        if (!v->active || !(v->gate || fresh))
            continue;
        pc |= 1u << note % 12u;
        lo = note < lo ? note : lo;
        hi = note > hi ? note : hi;
        if (fresh) {
            moved = 1;
            if (drum_track(t))
                lanes |= 1u << drum_lane(note);
            if ((int32_t)(v->age - top) > 0) {
                top = v->age;
                last = note;
            }
        }
    }
    if (pc && !drum_track(t))
        play.t = fm1_ms;
    moved |= pc && !chord_kit(t) && ((pc & ~(uint32_t)play.pc) || lo < play.lo || hi > play.hi);
    if (moved) {
        play.t = fm1_ms;
        play.age = top;
        play.pc = (uint16_t)pc;
        play.lo = (uint8_t)lo;
        play.hi = (uint8_t)hi;
        if (drum_track(t)) {
            for (l = NLANE; l--;)                    /* the first lane struck, and how many with it */
                if ((lanes >> l) & 1u) {
                    n++;
                    str_cpy(play.s, drum_lane_name(t, l), sizeof play.s);
                }
            if (n > 1u) {
                str_cpy(play.s + str_len(play.s), " +", 3);
                fmt_int(play.s + str_len(play.s), (int32_t)n - 1);
            }
        } else if (chord_kit(t))
            play_struck(t, play.s, last);
        else
            play_notes(play.s, pc, lo);
    } else if (fm1_ms - play.t > PLAY_HOLD_MS) {
        play.s[0] = 0;
        play.pc = 0;
    }
    return play.s;
}
