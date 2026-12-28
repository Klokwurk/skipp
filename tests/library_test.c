/* SPDX-License-Identifier: GPL-3.0-only */
/* Skipp: one buffer, a small bank, a library outside. On the firmware's own sources (tests/smx_path_test.c's unit: its
 * buttons, main loop and 1 MiB NOR), built with the samples the FM-1 ships with (tools/gen_samples.py --no-loops):
 *   buffer   a USB recording (HOME + OCT+, REC .. REC) stays in RAM: no flash is touched until SAVE, HOME drops it, and
 *            it cannot open while a pattern plays
 *   bank     SAVE puts it in the track's user slot; it sounds the same after a power cycle, with nothing plugged in
 *   library  SLICE's BREAK and FUNK are not in the firmware: a slot with that name plays for the factory presets, any
 *            other name does not, and an erased one stops
 *   tests/library_test */
#define FELUCCA_SAMPLER 1
#define SMX_PATH_LIB
static void fm1_wdt_feed(void);
/* the USB side is tests/usb_sample_test.c's: here the port can receive, and its packets come from feed() */
static int usb_audio_can_receive(void) { return 1; }
static void usb_audio_switch(unsigned mode, unsigned ms) { (void)mode; (void)ms; }
#include "smx_path_test.c"

static int feed_n;
static void feed(uint32_t frames_n)                      /* 44.1 kHz stereo packets from the USB interrupt: a 441 Hz sine */
{
    int16_t p[88];
    while (frames_n) {
        uint32_t k = frames_n < 44u ? frames_n : 44u, i;
        for (i = 0; i < k; i++, feed_n++)
            p[2u * i] = p[2u * i + 1u] = (int16_t)(12000.0 * sin(feed_n * 2.0 * M_PI / 100.0));
        sample_record_pcm(p, k);
        frames_n -= k;
    }
}
static void chord(uint32_t held, uint32_t label)         /* label pressed with held down, then both let go */
{
    fm1_in.buttons |= 1u << panel.btn[held];
    host_pressed |= 1u << panel.btn[held];
    frame();
    press(label);
    fm1_in.buttons = 0;
    frame(); frame();
}
static void sampler_open(void)
{
    set_engine_of(TSEL, ENGI_SAMPLE);
    TSEL->p[P_E0] = (int16_t)SMP_NSETS;                    /* SET USR1 */
    frames(320);
    go_home(); frame();
    chord(B_OCTDN, B_REC);
    sample_record_usb(1);
}
static double tone(uint32_t note, double hz, double *rms)   /* the share of a held note's energy at hz */
{
    static int32_t o[2 * CTL];
    double re = 0, im = 0, e = 0;
    uint32_t b, i, n = 0;
    song.master_q12 = MASTER_FULL;
    trk_all_off(TSEL);
    for (b = 0; b < 200u; b++) mix_block(o, CTL);
    trk_note_on(TSEL, note, 100);
    for (b = 0; b < 12000u / CTL; b++) {
        mix_block(o, CTL);
        for (i = 0; b * CTL >= 2000u && i < CTL; i++, n++) {
            double x = o[2u * i];
            re += x * cos(n * 2.0 * M_PI * hz / 44100.0);
            im += x * sin(n * 2.0 * M_PI * hz / 44100.0);
            e += x * x;
        }
    }
    trk_note_off(TSEL, note);
    *rms = sqrt(e / n);
    return e > 0 ? 2.0 * (re * re + im * im) / (n * e) : 0;
}
static void name_slot(uint32_t k, const char *nm)
{
    nor_slot(k, 1, 10000u);
    memset(nor + 0xA0000u + k * 0x14000u + offsetof(smp_user_hdr_t, name), 0, 8);
    memcpy(nor + 0xA0000u + k * 0x14000u + offsetof(smp_user_hdr_t, name), nm, strlen(nm));
}

int main(void)
{
    static uint8_t before[sizeof nor];
    uint32_t erases, i, n;
    double rms, share;
    setvbuf(stdout, NULL, _IONBF, 0);
    memset(nor, 0xFF, sizeof nor);
    power_cycle();

    sampler_open();
    check("OCT- + REC on a SAMPLE track opens the recorder", sample_modal && srec.state == SR_IDLE, "state %d", srec.state);
    memcpy(before, nor, sizeof nor);
    erases = nor_erases;
    press(B_REC);
    feed(44100);
    check("REC records what comes over USB", srec.state == SR_RECORD && srec.n == 22050u, "%u samples", srec.n);
    press(B_REC);
    frames(500);
    check("buffer: the take is in RAM, no flash touched before SAVE",
          srec.state == SR_TAKE && nor_erases == erases && !memcmp(before, nor, sizeof nor), 0);
    press(B_HOME);
    frames(500);
    check("HOME on a take not saved asks first", sample_modal && srec.confirm == 2u, 0);
    press(B_HOME);
    frames(500);
    check("HOME again drops it: the bank as it was", !sample_modal && !usr_nz[0] &&
          !memcmp(before + 0xA0000u, nor + 0xA0000u, 3u * 0x14000u), 0);

    sampler_open();
    press(B_REC); feed(44100); press(B_REC);
    press(B_SAVE);
    frames(500);
    check("bank: SAVE puts it in USR1, the take stays", sample_modal && srec.state == SR_TAKE && srec.confirm == SR_SAVED &&
          usr_nz[0] == 1u && TSEL->p[P_E0] == (int16_t)SMP_NSETS, "nz %u", usr_nz[0]);
    memcpy(before, nor, sizeof nor);
    turn(EN_K1, 1);                                          /* (Skipp 0.9.5) another cut of it into USR2 */
    turn(EN_K3, 20);
    turn(EN_K4, -20);
    i = sr_ranges[0].start;
    n = sr_ranges[0].end;
    check("  KNOB 1: USR2, KNOB 3 and 4 trim on", srec.slot == 1u && i && n < srec.n && !srec.confirm, "%u..%u of %u", i, n, srec.n);
    press(B_SAVE);
    frames(500);
    {
        const smp_user_hdr_t *a = (const smp_user_hdr_t *)smp_user_xip(0), *b = (const smp_user_hdr_t *)smp_user_xip(1);
        check("  SAVE: that cut in USR2, the first one in USR1 untouched", sample_modal && usr_nz[1] == 1u && !a->rsv2[0] &&
              b->rsv2[0] == i && (b->rsv2[1] & SMP_TRIM_MASK) == n && b->crc == a->crc &&
              !memcmp(before + 0xA0000u, nor + 0xA0000u, 0x14000u), "%u..%u", b->rsv2[0], b->rsv2[1] & SMP_TRIM_MASK);
    }
    press(B_SAVE);
    check("  SAVE again: asks before it replaces that one", srec.confirm == 1u && sample_modal, 0);
    press(B_HOME);
    frames(500);
    check("  HOME leaves at once; the track plays the slot saved last", !sample_modal && TSEL->p[P_E0] == (int16_t)SMP_NSETS + 1, 0);
    TSEL->p[P_E0] = (int16_t)SMP_NSETS;
    share = tone(60, 441.0, &rms);
    check("bank: it plays the recording (a 441 Hz tone)", share > 0.9 && rms > 0, "%.1f %% at 441 Hz, rms %.0f", share * 100, rms);
    sample_record_usb(0);
    power_cycle();
    set_engine_of(TSEL, ENGI_SAMPLE);
    TSEL->p[P_E0] = (int16_t)SMP_NSETS;
    frames(320);
    share = tone(60, 441.0, &rms);
    check("bank: the same after a power cycle, no USB", usr_nz[0] == 1u && share > 0.9 && rms > 0,
          "%.1f %% at 441 Hz, rms %.0f", share * 100, rms);

    go_home(); frame();
    chord(B_OCTDN, B_EDIT);
    check("OCT- + EDIT opens the bank to trim it; no octave", sample_modal && srec.state == SR_TAKE && srec.n && !song.octave, "state %d", srec.state);
    press(B_HOME);
    frames(500);
    go_home(); frame();
    transport_req = 1;
    frames(100);
    chord(B_OCTDN, B_REC);
    check("the recorder does not open while a pattern plays", song.playing && !sample_modal, 0);
    transport_req = 2;
    frames(100);

    check("library: BREAK and FUNK are not in the firmware", !SLC_BREAK.len && !SLC_FUNK.len && !slc_get(0) &&
          !slc_get(SLC_SRC_FUNK), 0);
    name_slot(1, "BREAK");
    name_slot(2, "FUNK");
    power_cycle();
    check("library: a slot named BREAK, one named FUNK stand in, from power-on",
          slc_get(0) == &slc_usr[1] && slc_get(SLC_SRC_FUNK) == &slc_usr[2], 0);
    for (i = 0; i < NELEM(SLICE_PRESETS); i++) {
        host_preset(TSEL, ENGI_SLICE, i);
        TSEL->engine = TSEL->eng_req;
        tone(60, 441.0, &rms);
        if (snd_missing(TSEL, &erases) || !(rms > 0))
            break;
    }
    check("library: every SLICE factory preset sounds and misses nothing", i == NELEM(SLICE_PRESETS), "%u of %u", i,
          (uint32_t)NELEM(SLICE_PRESETS));
    name_slot(1, "BREAKS");
    smp_user_scan(1);
    memset(nor + 0xA0000u + 2u * 0x14000u, 0xFF, 0x14000u);
    smp_user_scan(2);
    check("library: another name, or an erased slot, does not", !slc_get(0) && !slc_get(SLC_SRC_FUNK) &&
          slc_get(2) == &slc_usr[1], 0);
    printf("library test: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
