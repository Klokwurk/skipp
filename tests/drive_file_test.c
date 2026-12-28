/* SPDX-License-Identifier: GPL-3.0-only */
/* Skipp: sounds from a USB drive, on the firmware's own sources (tests/smx_path_test.c's unit: its buttons, main loop and
 * flash). usb_drive_read() is an image file here; what carries it over USB is tests/usb_drive_test.c's. The images are
 * dosfstools' and mtools' (tests/drive_images.py).   tests/drive_file_test IMAGE good|exfat|blank|fuzz|rec */
#define FELUCCA_SAMPLER 1
#define FELUCCA_USB_MIC 1
#define SMX_PATH_LIB
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
static void fm1_wdt_feed(void);
static int host_rx;                                     /* USB AUDIO takes sound from a computer or phone */
static int usb_audio_can_receive(void) { return host_rx; }
static void usb_audio_switch(unsigned mode, unsigned ms) { (void)mode; (void)ms; }
static unsigned host_gen, host_input, host_reads, host_fail_at;
static FILE *host_img;
static unsigned host_sectors;
static void usb_mic_select(unsigned input) { host_input = input; }
static unsigned usb_mic_status(void);
static unsigned usb_drive_gen(void) { return host_input == 2u ? host_gen : 0u; }
static int usb_drive_read(unsigned lba, unsigned char *b, unsigned n)
{
    host_reads++;
    if (!usb_drive_gen() || lba >= host_sectors || n > host_sectors - lba || (host_fail_at && host_reads >= host_fail_at))
        return -1;
    fseek(host_img, (long)lba * 512, SEEK_SET);
    return fread(b, 512, n, host_img) == n ? 0 : -1;
}
#include "smx_path_test.c"
static unsigned usb_mic_status(void) { return host_input != 2u ? USB_MIC_OFF : host_gen ? USB_DRIVE_READY : USB_MIC_WAIT; }

static void chord(uint32_t held, uint32_t label)
{
    fm1_in.buttons |= 1u << panel.btn[held];
    host_pressed |= 1u << panel.btn[held];
    frame();
    press(label);
    fm1_in.buttons = 0;
    frame(); frame();
}
/* (Skipp) the buttons the LEDs show as doing something in the recorder, bit B_*: brighter than the glow */
#define BB(x) (1u << B_##x)
static uint32_t rec_leds(void)
{
    uint32_t k, m = 0;
    ui_leds();
    for (k = 0; k < 41u; k++)                           /* (the stub key map has none: 4 LEDs a column) */
        led_pos[k] = (uint8_t)((k / 4u) << 3 | (1u + k % 4u));
    ui_leds();
    for (k = 0; k < NB; k++) {
        uint8_t q = led_pos[panel.btn[k]];
        m |= (uint32_t)(((fm1_led[q >> 3] | fm1_led_breath[q >> 3] | fm1_led_up[q >> 3] | fm1_led_mid[q >> 3]) >> (q & 7u)) & 1u) << k;
    }
    return m;
}
static void files_open(void)
{
    set_engine_of(TSEL, ENGI_SAMPLE);
    TSEL->p[P_E0] = (int16_t)SMP_NSETS;
    frames(320);
    go_home(); frame();
    chord(B_OCTDN, B_REC);
}
static int find(const char *s)                          /* the cursor onto the row of that name, by the knob */
{
    uint32_t i;
    for (i = 0; i < df.n && strncasecmp(DF->row[i].name, s, DF_NAME - 1u); i++)
        ;
    if (i == df.n)
        return 0;
    turn(EN_PRESET, (int32_t)i - (int32_t)df.cur);
    return df.cur == i;
}
static double take_tone(double hz, double *amp)         /* the share of the take's energy at hz, at the take's rate */
{
    uint32_t pos = 0;
    int32_t pcm[2] = {0, 0};
    double re = 0, im = 0, e = 0, w = 2.0 * M_PI * hz / SR_RATE[srec.quality];
    while (pos < srec.n) {
        adpcm_data_next(SR_DATA, &pos, pcm);
        re += pcm[0] * cos(w * pos);
        im += pcm[0] * sin(w * pos);
        e += (double)pcm[0] * pcm[0];
    }
    *amp = 2.0 * sqrt(re * re + im * im) / srec.n;
    return e > 0 ? 2.0 * (re * re + im * im) / (srec.n * e) : 0;
}
static void shot(const char *name)
{
    const char *dir = getenv("DRIVE_SHOTS");
    char p[300];
    FILE *f;
    if (!dir)
        return;
    snprintf(p, sizeof p, "%s/%s.ppm", dir, name);
    f = fopen(p, "wb");
    fprintf(f, "P6 240 240 255\n");
    for (uint32_t i = 0; i < 240u * 240u; i++) {
        uint16_t c = (uint16_t)(host_screen[i] >> 8 | host_screen[i] << 8);
        fputc(c >> 11 << 3, f); fputc((c >> 5 & 63) << 2, f); fputc((c & 31) << 3, f);
    }
    fclose(f);
}

static void good(void)
{
    static const struct { const char *name; uint32_t n; } T[] = {
        {"KICK.WAV", 11025}, {"A long name, with spaces and ends.wav", 11025}, {"float96.wav", 11025}, {"eight.wav", 11025},
        {"up16k.wav", 11025}, {"odd rate.wav", 11025}, {"nolength.wav", 11025}};
    static const struct { const char *name; uint32_t err; } BAD[] = {
        {"bad.wav", DF_E_WAV}, {"mp3 inside.wav", DF_E_KIND}, {"empty.wav", DF_E_WAV}};
    static uint8_t before[sizeof nor];
    uint32_t i, dirs = 0, erases, bad = 0;
    double amp, share;
    files_open();
    check("the recorder shows the drive's files", sample_modal && sample_record_files() && !df.err, "%u rows, err %u", df.n, df.err);
    shot("list");
    while (dirs < df.n && DF->row[dirs].size == DF_DIR)
        dirs++;
    for (i = 1; i < df.n; i++)
        bad += df_after(&DF->row[i - 1u], &DF->row[i]) != 0;
    check("folders first, in order; no text files, no Mac leftovers, no label", dirs == 2u && !bad && df.n == 14u, "%u rows", df.n);
    memcpy(before, nor, sizeof nor);
    erases = nor_erases;
    for (i = 0; i < NELEM(T); i++) {
        int f = find(T[i].name);
        press(B_PLAY);
        share = srec.state == SR_TAKE ? take_tone(441.0, &amp) : 0;
        check(T[i].name, f && srec.state == SR_TAKE && !srec.clipped && abs((int)srec.n - (int)T[i].n) <= 3 && share > 0.97 &&
              fabs(amp - 16384.0) < 500.0 && sr_preview.remaining, "%u samples, %.1f %% at 441 Hz, peak %.0f", srec.n, share * 100, amp);
        if (!i) shot("take");
        press(B_REC);
        check("  REC goes back to the list, where it was", sample_record_files() && !strncasecmp(DF->row[df.cur].name, T[i].name, DF_NAME - 1u), 0);
    }
    for (i = 0; i < NELEM(BAD); i++) {
        int f = find(BAD[i].name);
        press(B_PLAY);
        check(BAD[i].name, f && df.err == BAD[i].err && srec.state == SR_IDLE && sample_record_files(), "says %s", SR_FILE_ERROR[df.err]);
    }
    shot("error");
    find("minute.wav");
    press(B_PLAY);
    check("a minute: what fits, and it says so", srec.state == SR_TAKE && srec.clipped && srec.n == SR_MAX_SAMPLES && take_tone(441.0, &amp) > 0.97, "%u samples", srec.n);
    shot("clipped");
    press(B_REC);
    turn(EN_K2, 2);
    press(B_PLAY);
    check("K2 at 7350 Hz: more of it", srec.clipped && srec.n == SR_MAX_SAMPLES && srec.quality == 2u && take_tone(441.0, &amp) > 0.97, 0);
    press(B_REC);
    turn(EN_K2, -2);
    find("tiny.wav");
    press(B_PLAY);
    check("a file of four frames does not upset it", srec.state == SR_TAKE && srec.n == 2u, "%u samples", srec.n);
    press(B_REC);
    fm1_in.buttons = 1u << panel.btn[B_HOME];
    find("minute.wav");
    host_pressed = 1u << panel.btn[B_PLAY];
    frame();
    fm1_in.buttons = 0;
    check("HOME held stops a load", df.err == DF_E_STOP && srec.state == SR_IDLE, "err %u state %u", df.err, srec.state);
    check("none of it touched the flash", nor_erases == erases && !memcmp(before, nor, sizeof nor), 0);

    find("Many");
    press(B_PLAY);
    check("850 files: the first 800 rows", df.n == DF_MAX && df.more && !strcmp(DF->row[0].name, "..") && df.dir, "%u", df.n);
    shot("many");
    press(B_PLAY);
    check(".. goes back up, onto the folder it came from", !df.dir && !strcmp(DF->row[df.cur].name, "Many"), 0);
    find("LOOPS");
    press(B_PLAY);
    find("Deep Folder");
    press(B_PLAY);
    find("deep.wav");
    press(B_PLAY);
    check("a file two folders down", srec.state == SR_TAKE && srec.n == 11025u, 0);
    press(B_REC);
    find("..");
    press(B_PLAY);
    check(".. from there: LOOPS", df.dir && !strcmp(DF->row[df.cur].name, "Deep Folder"), 0);
    if (find("BREAK.wav")) {
        for (i = 0; i < 2u; i++) {
            find(i ? "FUNK.wav" : "BREAK.wav");
            turn(EN_K1, 1);
            press(B_PLAY);
            check(i ? "FUNK.wav loads whole" : "BREAK.wav loads whole", srec.state == SR_TAKE && !srec.clipped, "%u samples", srec.n);
            press(B_SAVE);
            frames(500);
            files_open();
            check("saved; the recorder opens again in the same folder", df.dir && !strcasecmp(DF->row[df.cur].name, i ? "FUNK.wav" : "BREAK.wav"), 0);
            turn(EN_K1, i ? -2 : 1);
        }
        press(B_HOME);
        frames(100);
        power_cycle();
        check("they play for SLICE's BREAK and FUNK after a power cycle", slc_get(0) == &slc_usr[1] && slc_get(SLC_SRC_FUNK) == &slc_usr[2], 0);
        sample_input_pref = SAMPLE_INPUT_DRIVE;
        usb_settings_apply();
        TSEL->p[P_E0] = (int16_t)SMP_NSETS;
        files_open();
        turn(EN_K1, 1);
        press(B_EDIT);
        check("EDIT opens a saved file for trimming, its name kept", srec.state == SR_TAKE && !strcmp(srec.name, "BREAK"), 0);
        turn(EN_K1, -1);
        press(B_REC);
    }
    turn(EN_K3, 2);
    check("K3: BOARD, an empty slot", srec.type == SR_BOARD && sample_record_files(), 0);
    shot("pads");
    while (df.dir) { turn(EN_PRESET, -900); press(B_PLAY); }
    host_notes = 1u << SMP_PAD_KEYS[2]; frame();
    find("KICK.WAV"); press(B_PLAY);
    check("a file onto pad 3", srec.state == SR_TAKE && srec.pad == 2u && sample_record_can_save(), 0);
    press(B_SAVE);
    check("SAVE keeps it, the take stays; REC goes back to the files", srec.confirm == SR_SAVED && (press(B_REC), sample_record_files()) && sample_record_pad_mask() == 1u << SMP_PAD_KEYS[2], "%x", sample_record_pad_mask());
    host_notes = 1u << SMP_PAD_KEYS[5]; frame();
    find("up16k.wav"); press(B_PLAY); press(B_SAVE); press(B_REC);
    check("another onto pad 6", usr_nz[0] == 2u && usr_pads[0], "%u pads", usr_nz[0]);
    host_gen = 0;
    frames(100);
    check("the drive pulled: the list goes", !sample_record_files() && sample_modal, 0);
    shot("waiting");
    host_gen = 2;
    frames(100);
    check("LEDs: the files: PLAY opens, HOME leaves, no REC", (rec_leds() & (BB(PLAY) | BB(HOME) | BB(REC) | BB(SAVE))) ==
          (BB(PLAY) | BB(HOME)), "%x", rec_leds());
    check("plugged in again: from the top", sample_record_files() && !df.dir && df.n, 0);
    find("float96.wav");
    host_fail_at = host_reads + 12u;
    press(B_PLAY);
    check("pulled in the middle of a file: no half take", srec.state == SR_IDLE && df.err == DF_E_READ, 0);
    host_fail_at = 0;
}

static void sound(uint32_t ms, double hz)                /* a computer plays a tone at the recorder: 1 ms packets */
{
    static uint32_t at;
    for (uint32_t i = 0; i < ms; i++) {
        int16_t pcm[88];
        for (uint32_t k = 0; k < 44u; k++, at++)
            pcm[2u * k] = pcm[2u * k + 1u] = (int16_t)(8000.0 * sin(2.0 * M_PI * hz * at / 44100.0));
        sample_record_usb(1);
        sample_record_pcm(pcm, 44u);
    }
    frame();
}
/* sample i of the take, and whether the wave crosses zero there (it, or the one beside it, the other side) */
static int32_t take_at(uint32_t i)
{
    uint32_t pos = 0;
    int32_t p[2] = {srec.seed[0], srec.seed[1]};
    while (pos <= i)
        adpcm_data_next(SR_DATA, &pos, p);
    return p[0];
}
static int crosses(uint32_t i)
{
    int32_t v = take_at(i), a = i ? take_at(i - 1u) : v, b = i + 1u < srec.n ? take_at(i + 1u) : v;
    return !v || ((v ^ a) < 0 && abs(v) <= abs(a)) || ((v ^ b) < 0 && abs(v) <= abs(b));
}
static int near(uint32_t a, uint32_t b, uint32_t d) { return (a > b ? a - b : b - a) <= d; }
/* the recorder as someone new to it goes through it: computer sound in, a take, trimmed, kept; what can't be lost */
static void rec(void)
{
    double amp;
    uint32_t cut;
    sample_input_pref = SAMPLE_INPUT_EXT;
    usb_settings_apply();
    files_open();
    check("USB AUDIO off: the recorder says so, REC does nothing", sample_modal && (press(B_REC), srec.state == SR_IDLE), 0);
    shot("rec_off");
    press(B_HOME); frame(); frame();
    host_rx = 1;
    files_open();
    shot("rec_silent");
    check("LEDs: an empty bank: REC and HOME, no other button", rec_leds() == (BB(REC) | BB(HOME)), "%x", rec_leds());
    sound(50, 441.0);
    check("sound comes in: the meter", srec.meter > 6000u && srec.state == SR_IDLE, "%u", srec.meter);
    press(B_EDIT);
    check("EDIT on an empty bank says it is empty", srec.state == SR_ERROR && srec.fault == 2u, 0);
    shot("rec_empty");
    press(B_REC);
    sound(1000, 441.0);
    shot("rec_on");
    check("REC records", srec.state == SR_RECORD && srec.n == 22000u, "%u samples", srec.n);
    check("LEDs: recording: REC, SAVE, HOME", rec_leds() == (BB(REC) | BB(HOME) | BB(SAVE)), "%x", rec_leds());
    press(B_HOME); frame();
    check("LEDs: a take: SAVE REC PLAY HOME, FX NORMALIZE, OCT+ big steps, OCT- more knobs, SEL zoom, EDIT back", rec_leds() ==
          (BB(REC) | BB(HOME) | BB(SAVE) | BB(PLAY) | BB(FX) | BB(OCTUP) | BB(OCTDN) | BB(EDIT) | BB(SCL)), "%x", rec_leds());
    check("HOME while recording stops it, the take kept", srec.state == SR_TAKE && sample_modal && take_tone(441.0, &amp) > 0.97, 0);
    shot("rec_take");
    press(B_HOME); frame();
    check("HOME on a take not saved asks first", sample_modal && srec.confirm == 2u, 0);
    shot("rec_leave");
    press(B_PLAY);
    check("  PLAY: stays, plays it", sample_modal && !srec.confirm && sr_preview.remaining, 0);
    turn(EN_K3, 20); turn(EN_K4, -20);
    check("K3 START, K4 END: about 40 ms in from each end, where the wave crosses zero", near(sr_ranges[0].start, 880u, 26u) &&
          near(sr_ranges[0].end, 22000u - 880u, 26u) && crosses(sr_ranges[0].start) && crosses(sr_ranges[0].end - 1u), "%u %u",
          sr_ranges[0].start, sr_ranges[0].end);
    cut = sr_ranges[0].start;
    {
        uint32_t i, was, ok = 1;
        for (i = 0; i < 60u; i++) {                         /* a detent always gets on, and lands on a crossing */
            was = sr_ranges[0].start; turn(EN_K3, i < 40u ? 1 : -1);
            ok &= (i < 40u ? sr_ranges[0].start > was : sr_ranges[0].start < was) && crosses(sr_ranges[0].start);
        }
        check("  each click moves on to another crossing, both ways", ok, "at %u", sr_ranges[0].start);
        turn(EN_K3, -100); check("  all the way back: the first sample", sr_ranges[0].start == 0u, "%u", sr_ranges[0].start);
        turn(EN_K4, 100); check("  .. and the last", sr_ranges[0].end == srec.n, "%u", sr_ranges[0].end);
    }
    turn(EN_K3, 20); turn(EN_K4, -20);
    cut = sr_ranges[0].start;
    press(B_SAVE); frame(); frame();
    check("SAVE keeps it, the take stays; HOME leaves at once", sample_modal && srec.confirm == SR_SAVED, 0);
    press(B_HOME); frame(); frame();
    check("  the track plays it", !sample_modal && usr_nz[0] == 1u && TSEL->p[P_E0] == (int16_t)SMP_NSETS, 0);
    frames(320); go_home(); frame();
    chord(B_OCTDN, B_EDIT);
    check("OCT- + EDIT opens it to trim, its cut as saved", srec.state == SR_TAKE && sr_ranges[0].start == cut, "%u, was %u", sr_ranges[0].start, cut);
    press(B_HOME); frame(); frame();
    check("  nothing unsaved: HOME leaves at once", !sample_modal, 0);
    files_open();
    press(B_REC); sound(300, 441.0); press(B_REC);
    press(B_HOME); press(B_SAVE);
    check("SAVE after HOME's question still asks before it replaces a bank", sample_modal && srec.confirm == 1u, 0);
    press(B_HOME); frame(); press(B_HOME); frame(); frame();
    check("HOME twice leaves it", !sample_modal && usr_nz[0] == 1u, 0);
    files_open();
    turn(EN_K1, 1); turn(EN_K3, 2);
    check("slot 2, a BOARD", srec.slot == 1u && srec.type == SR_BOARD, 0);
    press(B_REC); sound(300, 441.0); press(B_REC);
    shot("rec_pad");
    check("LEDs: a pad's take: the same", rec_leds() ==
          (BB(REC) | BB(HOME) | BB(SAVE) | BB(PLAY) | BB(FX) | BB(OCTUP) | BB(OCTDN) | BB(EDIT) | BB(SCL)), "%x", rec_leds());
    press(B_SAVE);
    check("a pad kept", usr_pads[1] && usr_nz[1] == 1u && srec.confirm == SR_SAVED, 0);
    press(B_EDIT);
    check("EDIT puts the take aside: the pads", srec.state == SR_IDLE, 0);
    shot("rec_pads");
    turn(EN_K1, -1);
    check("back on a bank with one sound: TONAL", srec.slot == 0u && srec.type == SR_TONAL, 0);
    turn(EN_K1, 1);
    check("on the pads again: BOARD", srec.slot == 1u && srec.type == SR_BOARD, 0);
}

static void alt_turn(uint32_t k, int32_t n)              /* a knob with OCT- held */
{
    fm1_in.buttons = 1u << panel.btn[B_OCTDN];
    turn(k, n);
    fm1_in.buttons = 0;
    frame();
}
static void key(uint32_t pad) { host_notes = 1u << SMP_PAD_KEYS[pad]; frame(); }
/* a take of four tones, 0.25 s each */
static const double FOUR[4] = {441.0, 882.0, 1323.0, 1764.0};
static void take4(void)
{
    press(B_REC);
    for (uint32_t i = 0; i < 4u; i++) sound(250, FOUR[i]);
    press(B_REC);
}
/* key note struck on the selected track, let go after ms: its sound's length (ms) and its tone's share of the energy */
static uint32_t strike(uint32_t note, uint32_t ms, double hz, double *share)
{
    static int32_t o[2 * CTL];
    static float y[2 * 44100 + CTL];
    double re = 0, im = 0, e = 0, top = 0;
    uint32_t b, i, n = 0, last = 0;
    TSEL->p[P_DLY] = TSEL->p[P_REV] = 0;
    TSEL->p[P_REL] = 20;
    song.master_q12 = MASTER_FULL;
    trk_all_off(TSEL);
    for (b = 0; b < 3000u; b++) mix_block(o, CTL);
    trk_note_on(TSEL, note, 100);
    for (b = 0; b < 2u * 44100u / CTL; b++) {
        if (b == ms * 44u / CTL) trk_note_off(TSEL, note);
        mix_block(o, CTL);
        for (i = 0; i < CTL; i++, n++) {
            double x = o[2u * i];
            re += x * cos(n * 2.0 * M_PI * hz / 44100.0);
            im += x * sin(n * 2.0 * M_PI * hz / 44100.0);
            e += x * x;
            y[n] = (float)fabs(x);
            top = fmax(top, y[n]);
        }
    }
    for (i = 0; i < n; i++) last = y[i] > top / 10.0 ? i : last;
    *share = e > 0 ? 2.0 * (re * re + im * im) / ((last + 1u) * e) : 0;
    return last * 1000u / 44100u;
}
static void leave(void) { press(B_HOME); frame(); if (sample_modal) press(B_HOME); frame(); frame(); frames(320); }

/* (0.9.6) TONAL, DRUM, BOARD; SPEED, REVERSE, CHOP, PLAY; a take cut onto several keys */
static void own(void)
{
    static uint8_t was[0x14000];
    uint32_t i, n, a, b, bad, ms;
    double amp, share, s2;
    int32_t before[64];
    sample_input_pref = SAMPLE_INPUT_EXT;
    usb_settings_apply();
    host_rx = 1;
    for (i = bad = 0; i < 3u; i++) {
        bad += sample_record_rate_of(i, 0) != 65536u / SR_DECIMATION[i];
        for (int32_t s = SR_SPEED_MIN; s <= SR_SPEED_MAX; s++)
            bad += !sample_record_rate_find(sample_record_rate_of(i, s)) ||
                   sample_record_rate() != sample_record_rate_of(i, s) || abs(srec.speed) > abs(s);
    }
    check("each RATE and SPEED is found again from what is stored, SPEED 100% exact", !bad, "%u", bad);
    files_open();
    take4();
    n = srec.n;
    /* REVERSE */
    turn(EN_K3, 100);
    a = sr_ranges[0].start;
    for (i = 0; i < 64u; i++) before[i] = take_at(300u * i + 700u);
    alt_turn(EN_K3, 1);
    for (i = 0, amp = 0; i < 64u; i++) amp = fmax(amp, fabs((double)before[i] - take_at(n - 1u - (300u * i + 700u))));
    check("OCT- + KNOB 3: the take turned round, its cut with it", srec.reversed && sr_ranges[0].end == n - a && !sr_ranges[0].start &&
          amp < 1200.0 && sr_preview.remaining, "off by %.0f of 8000 at most", amp);
    shot("own_alt");
    alt_turn(EN_K3, -1);
    for (i = 0, amp = 0; i < 64u; i++) amp = fmax(amp, fabs((double)before[i] - take_at(300u * i + 700u)));
    check("  .. and back", !srec.reversed && sr_ranges[0].start == a && amp < 1600.0, "off by %.0f", amp);
    /* SPEED */
    turn(EN_K3, -200);
    alt_turn(EN_K2, -12);
    check("OCT- + KNOB 2: SPEED 50%, heard at once", srec.speed == -12 && sr_preview.remaining > n * 3u, "%u frames of %u", sr_preview.remaining, n);
    sr_ranges[0].end = n / 4u;
    press(B_SAVE);
    check("a TONAL slot kept", usr_nz[0] == 1u && srec.confirm == SR_SAVED && sample_record_slot_type(0) == SR_TONAL, 0);
    leave();
    strike(60, 900, 220.5, &share);
    check("  C4 plays it an octave down", share > 0.8, "%.0f %% at 220 Hz", share * 100);
    ms = strike(60, 200, 220.5, &share);
    check("  a TONAL key let go ends it", ms < 400u, "%u ms", ms);
    chord(B_OCTDN, B_EDIT);
    check("  opened again: 50% still, or its equal", srec.state == SR_TAKE && sample_record_rate() == sample_record_rate_of(0, -12), "%d", srec.speed);
    leave();
    /* a BOARD: one take cut onto three keys */
    files_open();
    turn(EN_K1, 1); turn(EN_K3, 2); key(0);
    take4();
    shot("own_board");
    for (i = 0; i < 3u; i++) {
        key(i * 2u);
        sr_ranges[0] = (sr_range_t){n * i / 4u, n * (i + 1u) / 4u};
        srec.confirm = 0; ui.force = 1; frame();
        press(B_SAVE);
        check("  a cut of the take to a key, the take still there", srec.confirm == SR_SAVED && srec.n == n && usr_nz[1] == i + 1u, "%u sounds", usr_nz[1]);
        shot("own_saved");
    }
    press(B_SAVE);
    check("  the same key again: it asks", srec.confirm == 1u && usr_nz[1] == 3u, 0);
    leave();
    for (i = 0; i < 3u; i++) {
        ms = strike(53u + SMP_PAD_KEYS[i * 2u], 30, FOUR[i], &share);
        check("  a short tap plays all of its own sound, at its own pitch", ms > 230u && ms < 275u && share > 0.85, "%u ms, %.0f %% at %.0f Hz", ms, share * 100, FOUR[i]);
    }
    {
        static int32_t o[2 * CTL];
        trk_note_on(TSEL, 53, 100); mix_block(o, CTL); trk_note_off(TSEL, 53);
        song.playing = 1; seq_stop();
        for (b = 0; b < 16000u / CTL; b++) mix_block(o, CTL);
        for (i = a = 0; i < NVOICE; i++) a += TSEL->v[i].active;
        check("  STOP ends it", !a, "%u voices", a);
    }
    for (i = 0; i < 16u; i++) usr_mix[1][0][i] = (int16_t)(40 + i);
    /* a pad again: HELD, LOOP; the others and their LEVEL stay */
    chord(B_OCTDN, B_EDIT);
    check("OCT- + EDIT: the first key's sound", srec.state == SR_TAKE && srec.pad == 0u && !sample_record_can_save(), 0);
    alt_turn(EN_K4, 2);
    press(B_SAVE);
    check("  PLAY LOOP: SAVE keeps it without asking", srec.confirm == SR_SAVED && usr_nz[1] == 3u && usr_pad_word[1][2] >> 14 == SMP_LOOP, "%x", usr_pad_word[1][2]);
    check("  the others' LEVEL went with them", usr_mix[1][0][0] == 41 && usr_mix[1][0][1] == 42 && usr_mix[1][0][2] == 127, "%d %d", usr_mix[1][0][0], usr_mix[1][0][1]);
    leave();
    for (i = 0; i < 16u; i++) usr_mix[1][0][i] = 127;
    ms = strike(53, 900, FOUR[0], &share);
    check("  it goes round while held, and ends when let go", ms > 850u && ms < 1500u, "%u ms", ms);
    ms = strike(53u + SMP_PAD_KEYS[4], 30, FOUR[2], &s2);
    check("  the others as they were", ms > 230u && ms < 270u && s2 > 0.9, "%u ms, %.0f %%", ms, s2 * 100);
    /* CHOP */
    files_open();
    turn(EN_K1, 2); turn(EN_K3, 2);
    take4();
    turn(EN_K2, 2);
    check("CHOP 4: a piece a key", srec.chop == 2u && sr_ranges[4].end == n && sr_ranges[2].start == sr_ranges[1].end, 0);
    shot("own_chop");
    key(2);
    check("  its key: that piece, heard", srec.selected == 3u && sr_preview.remaining, 0);
    shot("own_piece");
    press(B_EDIT);
    alt_turn(EN_K1, -1);
    check("  OCT- + KNOB 1: DRUM", srec.type == SR_DRUM, 0);
    press(B_SAVE);
    check("  SAVE: a kit, the track on DRUM with it", usr_nz[2] == 4u && sample_record_slot_type(2) == SR_DRUM && TSEL->eng_req == ENGI_DRUM &&
          TSEL->p[P_E0] == DK_USR3, 0);
    shot("own_drum");
    leave();
    for (i = 0; i < 4u; i++) {
        ms = strike(DRUM_LANE_NOTE[i], 20, FOUR[i], &share);
        check("  a piece on each lane", ms > 230u && ms < 270u && share > 0.9, "%u ms, %.0f %%", ms, share * 100);
    }
    go_home(); frame();
    chord(B_OCTDN, B_REC);
    check("the recorder opens from a DRUM track too, on its kit", sample_modal && srec.slot == 2u && srec.type == SR_DRUM && srec.state == SR_IDLE, 0);
    shot("own_kit");
    memcpy(was, nor + 0xA0000u + 2u * 0x14000u, sizeof was);
    turn(EN_K3, 1);
    check("  KNOB 3 BOARD: SAVE offers it", srec.type == SR_BOARD && sample_record_can_save(), 0);
    press(B_SAVE);
    a = memcmp(was + 512, nor + 0xA0000u + 2u * 0x14000u + 512, 4u * 2756u);
    check("  the same sounds, a BOARD on SAMPLE", !a && sample_record_slot_type(2) == SR_BOARD && usr_nz[2] == 4u && TSEL->eng_req == ENGI_SAMPLE, 0);
    /* full: no room said, nothing written */
    press(B_REC); for (i = 0; i < 8u; i++) sound(1000, 441.0);
    check("a take as long as a slot", srec.state == SR_TAKE && srec.n == SR_MAX_SAMPLES, 0);
    key(9);
    check("  no room beside the others: SAVE does nothing", !sample_record_can_save() && (press(B_SAVE), usr_nz[2] == 4u && !srec.confirm), 0);
    shot("own_full");
    turn(EN_K1, -2); turn(EN_K2, 4); press(B_SAVE); press(B_SAVE);
    check("  16 pieces of it fill a slot (a TONAL one: asked first)", usr_nz[0] == 16u && usr_pads[0] && srec.confirm == SR_SAVED, "%u", usr_nz[0]);
    alt_turn(EN_K3, 1);
    check("  the longest take turns round", srec.reversed && take_tone(441.0, &amp) > 0.97, 0);
    a = nor_erases;
    leave();
    power_cycle();
    check("all there after a power cycle", usr_nz[0] == 16u && usr_nz[1] == 3u && usr_nz[2] == 4u && !nor_refused, 0);
}

static uint32_t black(uint32_t p) { uint32_t k = 0; while (!key_black(k) || key_place(k) != p) k++; return k; }
static uint32_t zone_now(void)                          /* the kit's pad (1..) struck last */
{
    static int32_t o[2 * CTL];
    uint32_t i, best = 0;
    mix_block(o, CTL);
    for (i = 0; i < NVOICE; i++)
        if (TSEL->v[i].active && TSEL->v[i].ph[0] < 200u)
            best = 1u + sample_record_note_pad(usr_zone[0][TSEL->v[i].s[5] & 31].lo);
    return best;
}
/* the keyboard's key k pressed and let go: the pad heard */
static uint32_t tap(uint32_t k)
{
    uint32_t z;
    fm1_in.notes = 1u << k; keyboard_block(); z = zone_now(); host_notes = 1u << k; frame();
    fm1_in.notes = 0; keyboard_block(); frame();
    return z;
}
/* (0.9.6) a lane's second sound: recorded, on the keys, the grid, in the pattern; TIMING FREE, a track's own */
static void kit(void)
{
    static project_t q;
    track_t *t = TSEL;
    uint32_t i, a, b, c;
    sample_input_pref = SAMPLE_INPUT_EXT;
    usb_settings_apply();
    host_rx = 1;
    files_open();
    turn(EN_K3, 1);
    take4();
    turn(EN_K2, 3);
    press(B_SAVE);
    key(0); press(B_EDIT); turn(EN_K2, -3);
    key(8); shot("kit_bd2"); press(B_SAVE);
    check("8 pieces on the lanes, a second BD on pad 9", usr_nz[0] == 9u && sample_record_slot_type(0) == SR_DRUM, "%u", usr_nz[0]);
    leave();
    check("the track is on DRUM; BD has two sounds, SD one", drum_track(t) && drum_second(t, 0) && !drum_second(t, 1), 0);
    frames(3000);
    a = tap(SMP_PAD_KEYS[0]); frames(1500);
    b = tap(SMP_PAD_KEYS[8]); frames(1500);
    c = tap(SMP_PAD_KEYS[9]); frames(1500);
    check("the white keys: pad 1, pad 9; pad 10, not recorded: lane 2's first", a == 1u && b == 9u && c == 2u, "%u %u %u", a, b, c);
    for (i = 0; i < NPAGES && PAGES[i].graph != GR_ROLL; i++)
        ;
    ui.home = 0; ui.page = (uint8_t)i; ui.lane = 1; frame();
    check("the grid", grid_on() && song.grid == 1u, "%u", ui.page);
    memset(t->step, 0, sizeof t->step); frame();
    a = tap(black(0)); frames(1500);
    tap(SMP_PAD_KEYS[0]);
    b = tap(black(0)); frames(1500);
    shot("kit_grid0");
    tap(SMP_PAD_KEYS[4]);
    check("lane key: BD; again: BD 2, heard", a == 1u && b == 9u && drum_var_on(t, 0), "%u %u", a, b);
    check("  step 1 has BD, step 5 BD 2", t->step[0].hit == 1u && !t->step[0].n && !t->step[4].hit && t->step[4].n == 1u && t->step[4].note[0] == DRUM_LANE_NOTE2[0], 0);
    shot("kit_grid");
    tap(SMP_PAD_KEYS[0]);
    check("  BD's step on BD 2: it becomes that", !t->step[0].hit && t->step[0].n == 1u, 0);
    tap(SMP_PAD_KEYS[0]);
    check("  .. and again: out", !step_starts(&t->step[0]), 0);
    grid_acc(t, 4, 0, 1);
    check("  an accent on it: kept, heard as the step's", (t->step[4].flags & SF_ACCENT) && t->step[4].note[0] == DRUM_LANE_NOTE2[0] && (grid_accents(t, &t->step[4]) & 1u), 0);
    grid_hit(t, 4, 1, 1);
    check("  another lane beside it leaves it", t->step[4].hit == 2u && t->step[4].n == 1u, 0);
    tap(black(0)); frames(1500);
    grid_hit(t, 4, 0, 0);
    check("  the lane off: both ways of it out, the other lane stays", t->step[4].hit == 2u && !t->step[4].n, 0);
    memset(t->step, 0, sizeof t->step);
    tap(black(0)); frames(1500);
    grid_hit(t, 0, 0, 1);
    nsel.a1 = 0; ui.cursor = 0; ui.bank = 0; clip.at = 0;
    sel_copy(t);
    ui.cursor = 2; nsel.a1 = 0; sel_paste(t);
    check("  a lane copied: BD 2 with it", t->step[2].n == 1u && t->step[2].note[0] == DRUM_LANE_NOTE2[0] && !t->step[2].hit, "%u %u", t->step[2].n, t->step[2].note[0]);
    tap(black(0)); frames(1500);
    /* a lane with a length of its own plays them in its round */
    memset(t->step, 0, sizeof t->step);
    tap(black(0)); frames(1500);
    grid_hit(t, 0, 0, 1);
    fine[trk_index(t)].len[0] = 3;
    transport_req = 1;
    for (i = a = b = 0; i < 16u * 5512u / CTL; i++) {
        uint32_t z = zone_now();
        a += z == 9u && b != 9u;
        b = z;
    }
    transport_req = 2; frames(100);
    check("  a lane of 3 steps: BD 2 every third", a >= 5u && a <= 7u, "%u in 16 steps", a);
    fine[trk_index(t)].len[0] = 0;
    drum_var[0] = 0;
    /* TIMING */
    rec_feel = 1u << 0 | 1u << 3;
    project_capture(&q);
    {
        project_store_t st;
        project_t back;
        a = proj_pack4(&st, &q) && proj_unpack4(&back, st.raw) && back.free == (PROJ_FREE | 9u);
        q.free = 0;
        a &= proj_pack4(&st, &q) && proj_unpack4(&back, st.raw) && !back.free;
    }
    check("TIMING FREE of tracks 1 and 4 goes with the project; one from before has none", a, 0);
    set_engine_of(t, ENGI_SAMPLE); t->p[P_E0] = SMP_NSETS; t->p[P_VOICE] = 0;
    frames(300);
    memset(t->step, 0, sizeof t->step);
    t->step[1] = (step_t){{0}, 0, ST_NOTE}; t->step[1].hit = 1;       /* (from the sample grid) */
    for (i = 0; i < NPAGES && PAGES[i].graph != GR_SAMPLE_GRID; i++)
        ;
    ui.home = 0; ui.page = (uint8_t)i; frame();
    song.rec = 1; transport_req = 1;
    {
        static int32_t o[2 * CTL];
        uint32_t len16;
        do mix_block(o, CTL); while (!song.playing || t->seq_idx != 1u);
        len16 = step_samples(t, div_samples((uint32_t)t->p[P_SDIV]), 1);
        while (t->seq_pos < len16 / 4u) mix_block(o, CTL);
        input_on(t, 55, 100); input_off(t, 55);
        while (t->seq_pos < len16 * 3u / 8u) mix_block(o, CTL);
        input_on(t, 57, 100); input_off(t, 57);
        a = fine_start(t, 1, 53); b = fine_start(t, 1, 55); c = fine_start(t, 1, 57);
        check("a BOARD, FREE: three sounds in one step, each its own time", t->step[1].n == 3u && !t->step[1].hit && !a && b >= 15u && b <= 17u && c >= 23u && c <= 25u,
              "%u notes, at %d %d %d of 64", t->step[1].n, a, b, c);
        rec_feel = 0;
        do mix_block(o, CTL); while (t->seq_idx != 3u);
        while (t->seq_pos < len16 / 4u) mix_block(o, CTL);
        input_on(t, 55, 100); input_off(t, 55);
        check("  STEP: on the step", step_starts(&t->step[3]) && !t->step[3].nudge, 0);
    }
    song.rec = 0; transport_req = 2; frames(100);
}

int main(int argc, char **argv)
{
    uint32_t i, k, seed = 1;
    setvbuf(stdout, NULL, _IONBF, 0);
    host_img = argc > 2 ? fopen(argv[1], "rb") : 0;
    if (!host_img)
        return 2;
    fseek(host_img, 0, SEEK_END);
    host_sectors = (uint32_t)(ftell(host_img) / 512);
    memset(nor, 0xFF, sizeof nor);
    power_cycle();
    sample_input_pref = SAMPLE_INPUT_DRIVE;
    usb_settings_apply();
    host_gen = 1;
    if (!strcmp(argv[2], "good"))
        good();
    else if (!strcmp(argv[2], "rec"))
        rec();
    else if (!strcmp(argv[2], "own"))
        own();
    else if (!strcmp(argv[2], "kit"))
        kit();
    else if (!strcmp(argv[2], "fuzz")) {                /* broken volumes and files: no crash (built with -fsanitize) */
        FILE *real = host_img;
        uint32_t size = host_sectors * 512u, loaded = 0;
        uint8_t *img = malloc(size), *at;
        fseek(real, 0, SEEK_SET);
        if (fread(img, 1, size, real) != size)
            return 2;
        host_img = fmemopen(img, size, "rb");
        setvbuf(host_img, NULL, _IONBF, 0);
        sample_modal = 1;
        for (i = 0; i < 1500u; i++) {
            uint8_t was[24];
            uint32_t where[24];
            for (k = 0; k < 24u; k++) {
                seed = seed * 1103515245u + 12345u;
                where[k] = k < 3u ? (seed >> 8) % 512u : 32u * 512u + (seed >> 4) % (1400u * 512u);
                was[k] = img[where[k]];
                at = &img[where[k]];
                seed = seed * 1103515245u + 12345u;
                if (k < 3u ? !(i & 3u) : 1)
                    *at = (uint8_t)(seed >> 16);
            }
            df.dir = 0;
            srec.state = SR_IDLE;
            srec.limit = SR_MAX_SAMPLES;
            if (!df_mount() && !df_list(0, 0))
                for (k = 0; k < df.n && k < 14u; k++) {
                    if (DF->row[k].size == DF_DIR)
                        continue;
                    srec.state = SR_IDLE;
                    loaded += !df_load(k, 0);
                }
            for (k = 24u; k--; )
                img[where[k]] = was[k];
        }
        check("1500 damaged drives read without harm", loaded > 0u, "%u files still loaded", loaded);
    } else {
        files_open();
        check(argv[2], sample_record_files() && !df.n && df.err == (strcmp(argv[2], "exfat") ? DF_E_FORMAT : DF_E_EXFAT), "says %s", SR_FILE_ERROR[df.err]);
        shot(argv[2]);
    }
    printf("drive file test: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
