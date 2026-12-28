/* SPDX-License-Identifier: GPL-3.0-only */
/* (Skipp) What is played on the selected track, for the header (ui_blocks.c): a note ("C#4"), a chord ("Cm7", over
 * another bass "C/E"; notes that make no chord Skiff names: the notes, "C D F#"), and on a track whose keys are no pitches
 * what they strike: a kit's lane ("KICK", with others at once "KICK +1"), a SLICE slice, a SAMPLE pad.
 * (0.9.4, Jason's) By hand only: the keys (their chord, the chord an ARP runs through) and MIDI IN, never what the pattern
 * plays. It changes when a note is struck, not as a chord's keys come up one by one, and stays PLAY_HOLD_MS after the last.
 * Included by ui_draw.c */
#define PLAY_HOLD_MS 2000u
static struct {
    uint32_t t;                                      /* when a note was last held or struck */
    uint8_t sel, at;                                 /* the track; a MONO one: the note named + 1 */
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

/* the notes held on track t, the selected one, by the panel's keys or by MIDI IN -> m (bit n: note n) */
static void play_held(const track_t *t, uint32_t m[4])
{
    uint32_t k, i, n;
    memset(m, 0, 16);
    for (k = 0; k < KB_N; k++)
        for (i = 0; kb_trk[k] == song.sel && i < kb_chn[k]; i++)
            m[(kb_chord[k][i] & 127u) / 32u] |= 1u << (kb_chord[k][i] % 32u);
    for (n = 0; n < 128u; n++)
        m[n / 32u] |= (uint32_t)(midi_note_held(t, n) != 0) << (n % 32u);
}
/* once a header: play.s as the keys are now */
static const char *play_now(void)
{
    const track_t *t = TSEL;
    uint32_t hit[4], held[4], i, n, pc = 0, lo = 0, lanes = 0, last, top = 0, any = 0;
    fm1_irq_off();
    memcpy(hit, played.hit, sizeof hit);
    memset(played.hit, 0, sizeof played.hit);
    last = played.last;
    if (played.trk != song.sel % NTRK)               /* (another track's: MIDI IN on its channel) */
        memset(hit, 0, sizeof hit);
    fm1_irq_on();
    if (play.sel != song.sel) {                      /* another track: from its next note */
        play.sel = song.sel;
        play.s[0] = 0;
        play.at = 0;
    }
    play_held(t, held);
    for (n = 128u; n--;) {
        uint32_t h = (hit[n / 32u] >> (n % 32u)) & 1u;
        any |= h;
        if (!h && !((held[n / 32u] >> (n % 32u)) & 1u))
            continue;
        top = top ? top : n + 1u;
        lo = n;
        pc |= 1u << n % 12u;
        lanes |= h && drum_track(t) ? 1u << drum_lane(n) : 0u;
    }
    if (pc && (any || !drum_track(t)))
        play.t = fm1_ms;
    if (pc && !chord_kit(t) && !drum_track(t) && trk_vmode(t) != V_POLY) {   /* (one note at a time: the last struck, then */
        n = play.at ? play.at - 1u : 0u;                 /* one still held) */
        n = any ? last : play.at && ((held[n / 32u] >> (n % 32u)) & 1u) ? n : top - 1u;
        if (any || play.at != n + 1u)
            note_name(play.s, n);
        play.at = (uint8_t)(n + 1u);
    } else if (any) {
        if (drum_track(t)) {
            for (n = 0, i = NLANE; i--;)             /* the first lane struck, and how many with it */
                if ((lanes >> i) & 1u) {
                    n++;
                    str_cpy(play.s, drum_lane_name(t, i), sizeof play.s);
                }
            if (n == 1u && drum_second_lane(last) < NLANE && drum_second(t, drum_lane(last)))
                str_cpy(play.s + str_len(play.s), " 2", 3);
            if (n > 1u) {
                str_cpy(play.s + str_len(play.s), " +", 3);
                fmt_int(play.s + str_len(play.s), (int32_t)n - 1);
            }
        } else if (chord_kit(t))
            play_struck(t, play.s, last);
        else
            play_notes(play.s, pc, lo);
    } else if (fm1_ms - play.t > PLAY_HOLD_MS)
        play.s[0] = 0;
    return play.s;
}
