/* SPDX-License-Identifier: GPL-3.0-only */
/* Hybrid: identical panel controls and screen on the FM-1 and in WebAssembly. */
#if FELUCCA_SAMPLER
#define SR_WAVE_W 216u
#define SR_WAVE_H 90
static struct {
    uint32_t n, start, end;
    uint8_t pad, overview;
    int16_t lo[SR_WAVE_W], hi[SR_WAVE_W];
} sr_wave __attribute__((section(".ramx")));
static uint8_t sr_screen_open;
enum { SR_CLEAR_OFF, SR_CLEAR_CONFIRM, SR_CLEAR_FAILED };
static uint8_t sr_clear;
#if FELUCCA_USB_MIC
static uint8_t sr_files_stale;
#include "drive_files.c"
#endif

static const char *const SR_TYPE_NAMES[SR_TYPES] = {"TONAL", "DRUM", "BOARD"};
static const char *const SR_PLAY_NAMES[] = {"ONCE", "HELD", "LOOP"};

/* what slot k holds: SR_TONAL .., SR_TYPES nothing */
static uint32_t sample_record_slot_type(uint32_t k)
{
    if (!usr_nz[k])
        return SR_TYPES;
    if (usr_pads[k])
        return ((const smp_user_hdr_t *)smp_user_xip(k))->rsv2[0] & SMP_BANK_DRUM ? SR_DRUM : SR_BOARD;
    return smp_board(k) ? SR_BOARD : SR_TONAL;
}

/* the take's pieces fit the slot beside the pads that stay */
static int sample_record_fits(void)
{
    uint32_t i, bytes = 0;
    if (!sample_record_pads())
        return 1;
    for (i = 0; i < sample_record_pieces(); i++)
        bytes += (sample_record_piece(i)->end - sample_record_piece(i)->start + 1u) / 2u;
    return bytes * 2u <= sample_record_pad_space();
}

/* SAVE does something: a take that isn't just what its pad has; with none, a bank of pads made a kit or a board */
static int sample_record_can_save(void)
{
    if (srec.state == SR_TAKE)
        return srec.n && sample_record_fits() && !(sample_record_pads() && sample_record_unchanged());
    return srec.state != SR_RECORD && sample_record_pads() && usr_pads[srec.slot] &&
           sample_record_slot_type(srec.slot) != srec.type;
}

/* .. and something goes with it: SAVE asks first. (A pad's own sound, trimmed: no) */
static int sample_record_replaces(void)
{
    uint32_t i, used = 0;
    if (!usr_nz[srec.slot] || srec.state != SR_TAKE)
        return 0;
    if (!sample_record_pads() || !usr_pads[srec.slot])
        return 1;
    for (i = 0; i < 16u; i++)
        used |= ((sample_record_pad_mask() >> SMP_PAD_KEYS[i]) & 1u) << i;
    if (!srec.chop && srec.from == srec.slot * 16u + srec.pad + 1u)
        return 0;
    return (used & sample_record_targets()) != 0u;
}

static const char *const SR_MIC_STATUS[USB_MIC_STATUS_COUNT] = {
    [USB_MIC_WAIT] = "WAITING FOR USB MIC",
    [USB_MIC_RETRY] = "RECONNECTING USB MIC",
    [USB_MIC_STARTING] = "STARTING USB MIC",
    [USB_MIC_READY] = "USB MIC READY",
    [USB_MIC_LOST] = "USB MIC DISCONNECTED",
    [USB_MIC_EMULATOR] = "USB MIC: FM1 ONLY",
    [USB_MIC_SPEED] = "USB SPEED UNSUPPORTED",
    [USB_MIC_EP0_SETUP] = "USB EP0 SETUP FAILED",
    [USB_MIC_EP0_DATA] = "USB EP0 DATA FAILED",
    [USB_MIC_EP0_DATA_LENGTH] = "USB EP0 BAD LENGTH",
    [USB_MIC_EP0_STATUS] = "USB EP0 STATUS FAILED",
    [USB_MIC_DEVICE_HEADER] = "USB DEVICE HEADER FAILED",
    [USB_MIC_ADDRESS] = "USB SET ADDRESS FAILED",
    [USB_MIC_DEVICE_DESC] = "USB NEW ADDRESS FAILED",
    [USB_MIC_CONFIG_HEADER] = "USB CONFIG HEADER FAILED",
    [USB_MIC_CONFIG_DESC] = "USB CONFIG DESC FAILED",
    [USB_MIC_FORMAT] = "USB FORMAT UNSUPPORTED",
    [USB_MIC_CONFIG] = "USB CONFIG FAILED",
    [USB_MIC_INTERFACE] = "USB STREAM SETUP FAILED",
    [USB_MIC_RATE] = "USB RATE SETUP FAILED",
    [USB_MIC_HUB] = "USB HUB SETUP FAILED",
    [USB_MIC_NO_FRAMES] = "USB NO BUS FRAMES",
    [USB_MIC_NO_AUDIO] = "USB MIC NO AUDIO",
    [USB_DRIVE_READY] = "USB DRIVE READY",
    [USB_DRIVE_NO_MEDIA] = "NO CARD IN READER",
    [USB_DRIVE_SECTORS] = "DRIVE NOT SUPPORTED",
    [USB_DRIVE_ERROR] = "USB DRIVE ERROR"
};

/* SAMPLE IN is a drive: the recorder shows its files instead of waiting for a signal */
static int sample_record_drive(void)
{
#if FELUCCA_USB_MIC
    return sample_input_pref == SAMPLE_INPUT_DRIVE;
#else
    return 0;
#endif
}

static const char *sample_record_status_name(uint32_t status)
{
    if (sample_record_drive())
        switch (status) {
        case USB_MIC_WAIT: case USB_MIC_LOST: return "WAITING FOR USB DRIVE";
        case USB_MIC_RETRY: return "RECONNECTING USB DRIVE";
        case USB_MIC_STARTING: return "STARTING USB DRIVE";
        case USB_MIC_FORMAT: return "NOT A USB DRIVE";
        }
    return SR_MIC_STATUS[status];
}

static uint32_t sample_record_mic_status(void)
{
#if FELUCCA_USB_MIC
    return usb_mic_status();
#else
    return USB_MIC_OFF;
#endif
}

static int sample_record_input_ready(uint32_t mic)
{
    return mic == USB_MIC_READY || (mic == USB_MIC_OFF && usb_audio_can_receive());
}

static int32_t sample_record_mic_detail(void)
{
#if FELUCCA_USB_MIC && USB_SAMPLE_RX
    return usb_mic_detail();
#else
    return USB_MIC_NO_DETAIL;
#endif
}

/* srec.confirm: saved, nothing changed since; the flash said no (1: SAVE again, 2: HOME or EDIT again) */
#define SR_SAVED 3u
#define SR_FAILED 4u
static void sample_record_close(void)
{
    uint32_t i;
    fm1_irq_off();
    sr_preview.remaining = 0;
    sample_monitor_reset();
    sample_record_stop();
    memset(dly_buf, 0, sizeof dly_buf);
    fx.dly_lp = fx.dly_lpr = fx.dpl = fx.dpr = fx.dmp = fx.dsp = 0;
    mi_r = mi_w;
    for (i = 0; i < NTRK; i++)
        trk_all_off(&trk[i]);
    srec.state = SR_OFF;
    srec.releasing = 1;                         /* consume the closing SAVE/HOME release, too */
    sample_modal = 0;
    fm1_irq_on();
    ui.force = sync_reload = 1;
}

static void sample_record_idle(void)
{
    sr_preview.remaining = 0;
    srec.n = srec.meter = srec.fault = srec.fresh = srec.confirm = srec.selected = srec.chop = srec.from = 0;
    srec.normalize = sample_norm_pref;
    srec.speed = 0;
    srec.state = SR_IDLE;
    sr_wave.n = 0;
    ui.force = 1;
}

/* the slot the selected track plays (SAMPLE's SET, DRUM's KIT): SMP_USER_SLOTS or more, none */
static uint32_t sample_record_track_slot(void)
{
    return (uint32_t)TSEL->p[P_E0] - (drum_track(TSEL) ? DK_USR1 : SMP_NSETS);
}

static void sample_record_open(void)
{
    uint32_t i;
    fm1_irq_off();
    sr_preview.remaining = 0;
    sample_monitor_reset();
    sr_screen_open = 0;
    sr_clear = SR_CLEAR_OFF;
#if FELUCCA_USB_MIC
    sr_files_stale = 1;                         /* the list was in the delay memory: read again */
#endif
    sample_modal = 1;
    for (i = 0; i < NTRK; i++) {
        trk_all_off(&trk[i]);
        memset(trk[i].v, 0, sizeof trk[i].v);
    }
    srec.track = song.sel;
    i = sample_record_track_slot();
    srec.slot = i < SMP_USER_SLOTS ? (uint8_t)i : 0u;
    srec.type = (uint8_t)sample_record_slot_type(srec.slot);
    if (srec.type == SR_TYPES)
        srec.type = drum_track(TSEL) ? SR_DRUM : SR_TONAL;
    srec.limit = SR_MAX_SAMPLES;
    srec.quality = srec.pad = 0;
    sample_record_idle();
    fm1_irq_on();
    ui.force = 1;
}

/* (Skipp) a cut moved by d to at: the zero crossing nearest there, so that the sound starts and ends without a click. Looked
 * for in [lo, hi): up to half the move back, so that a knob always gets on, and as far on as half a wave of 50 Hz; none
 * there: its quietest sample. The sample itself (an end is the one after it) */
static uint32_t sample_record_snap(uint32_t at, int32_t d, uint32_t lo, uint32_t hi)
{
    uint32_t on = SR_RATE[srec.quality] / 100u, back = (uint32_t)(d < 0 ? -d : d) / 2u, a, b, pos = 0, best = at;
    uint32_t far = ~0u, low = ~0u;
    int32_t pcm[2] = {srec.seed[0], srec.seed[1]}, was = 0;
    back = back < on ? back : on;
    a = d < 0 ? on : back;
    b = at + (d < 0 ? back : on);
    a = at > lo + a ? at - a : lo;
    b = b < hi ? b : hi;
    while (pos < b) {
        uint32_t i = pos, v, dist = i > at ? i - at : at - i;
        adpcm_data_next(SR_DATA, &pos, pcm);
        if (!(pos & 4095u))
            fm1_wdt_feed();
        v = (uint32_t)(pcm[0] < 0 ? -pcm[0] : pcm[0]);
        if (i >= a) {
            if (!v || (i > a && (was ^ pcm[0]) < 0)) {      /* it crosses: here, or one before if that is nearer 0 */
                if (dist < far) {
                    far = dist;
                    best = v && (uint32_t)(was < 0 ? -was : was) < v ? i - 1u : i;
                }
            } else if (far == ~0u && v < low) {
                low = v;
                best = i;
            }
        }
        was = pcm[0];
    }
    return best;
}

static void sample_record_trim(int32_t start, int32_t end)
{
    sr_range_t *r = &sr_ranges[srec.selected], *whole = &sr_ranges[0];
    uint32_t min = !srec.selected && srec.chop ? 2u * sample_record_pieces() : 1u;
    uint32_t lo = srec.selected ? whole->start : 0u;
    uint32_t hi = srec.selected ? whole->end : srec.n;
    r->start = clamp((int32_t)r->start + start, lo, r->end - min);
    if (start && r->start > lo && r->start < r->end - min)      /* (all the way out: the very first, or last, sample) */
        r->start = clamp(sample_record_snap(r->start, start, lo, r->end - min), lo, r->end - min);
    r->end = clamp((int32_t)r->end + end, r->start + min, hi);
    if (end && r->end < hi && r->end > r->start + min)
        r->end = clamp(sample_record_snap(r->end - 1u, end, r->start + min - 1u, hi) + 1u, r->start + min, hi);
    if (!srec.selected && srec.chop)
        for (uint32_t i = 1; i <= sample_record_pieces(); i++) {
            sr_range_t *pad = &sr_ranges[i];
            pad->start = clamp(pad->start, r->start, r->end - 1u);
            pad->end = clamp(pad->end, pad->start + 1u, r->end);
        }
}

#if FELUCCA_USB_MIC
/* ---- the files on a USB drive: pick one, and it is a take like a recorded one */
#define SR_FILE_ROWS 6
static const char *const SR_FILE_ERROR[] = {
    [DF_OK] = "NO WAV FILES HERE",
    [DF_E_READ] = "CANNOT READ THE DRIVE",
    [DF_E_EXFAT] = "EXFAT: FORMAT IT AS FAT32",
    [DF_E_FORMAT] = "FORMAT THE DRIVE AS FAT32",
    [DF_E_WAV] = "NOT A WAV FILE",
    [DF_E_KIND] = "SAVE THE WAV AS PCM",
    [DF_E_EMPTY] = "NO SOUND IN THIS FILE",
    [DF_E_STOP] = "STOPPED"
};

/* the list is on the screen: a drive is ready and there is no take */
static int sample_record_files(void)
{
    return sample_record_drive() && df.gen && (srec.state == SR_IDLE || srec.state == SR_ERROR);
}

static void sample_record_files_poll(void)
{
    uint32_t gen = sample_record_drive() ? usb_drive_gen() : 0u, cur = df.cur;
    if (srec.state != SR_IDLE && srec.state != SR_ERROR)
        return;
    if (gen && gen == df.gen && sr_files_stale) {
        df.fat_at = 0;
        df.err = (uint8_t)df_list(df.dir, 0);
        df.cur = (uint16_t)(cur < df.n ? cur : 0u);
        if (df.err)
            df.gen = 0;                                 /* (that folder is gone: from the root, below) */
    }
    sr_files_stale = 0;
    if (gen == df.gen)
        return;
    df.gen = gen;
    df.n = df.cur = 0;
    if (gen) {
        df.err = (uint8_t)df_mount();
        if (!df.err)
            df.err = (uint8_t)df_list(0, 0);
    }
    ui.force = 1;
}

static int sample_record_files_tick(uint32_t part)      /* a file on its way in: a bar, and HOME stops it */
{
    static uint32_t shown;
    if (part < shown || part >= shown + 8u) {
        shown = part;
        cv_begin(240, 43, T_BG);
        cv_text_in(0, 2, 240, &AF_S, "LOADING", T_TEXT, T_BG);
        cv_rect(10, 24, 220, 5, T_MID);
        cv_rect(10, 24, (part < 256u ? part : 256u) * 220u / 256u, 5, T_ACCENT);
        cv_blit(0, 197);
    }
    return (fm1_in.buttons >> panel.btn[B_HOME]) & 1u;
}

static void sample_record_files_open(void)
{
    if (df.cur >= df.n)
        return;
    const df_row_t *row = &DF->row[df.cur];
    if (row->size == DF_DIR) {
        df.err = (uint8_t)df_list(row->cluster, df.cur || !df.dir ? 0u : df.dir);
        return;
    }
    sr_preview.remaining = 0;
    sample_record_files_tick(0);
    df.err = (uint8_t)df_load(df.cur, sample_record_files_tick);
    sr_wave.n = 0;
    sr_wave.overview = 1;
    srec.fresh = 0;                                     /* (it is still on the drive) */
    if (!df.err)
        sample_preview_start(&sr_ranges[0]);
}

/* PLAY opens a folder or loads a file; the three knobs above K1 .. K4 walk the list */
static void sample_record_files_input(uint32_t pressed, int32_t turn)
{
    if (turn && df.n) {
        df.cur = (uint16_t)clamp((int32_t)df.cur + turn, 0, (int32_t)df.n - 1);
        df.err = DF_OK;
        ui.force = 1;
    }
    if ((pressed >> panel.btn[B_PLAY]) & 1u) {
        sample_record_files_open();
        ui.force = 1;
    }
}

static void sample_record_files_draw(void)
{
    uint32_t top = df.cur < SR_FILE_ROWS / 2u ? 0u : df.cur - SR_FILE_ROWS / 2u, i;
    uint32_t space = sample_record_pads() ? sample_record_pad_space() : SR_MAX_SAMPLES;
    const char *line = "PLAY: OPEN   EDIT: LOAD SLOT   HOME: EXIT";
    char b[DF_NAME + 8u];
    if (df.n > SR_FILE_ROWS && top > df.n - SR_FILE_ROWS)
        top = df.n - SR_FILE_ROWS;
    if (df.n <= SR_FILE_ROWS)
        top = 0;
    for (i = 0; i < SR_FILE_ROWS; i++) {
        uint32_t at = top + i, on = at == df.cur && df.n;
        uint16_t bg = on ? T_THEME : T_BG, ink = on ? T_BG : T_TEXT;
        cv_begin(240, 22, T_BG);
        if (at < df.n) {
            const df_row_t *row = &DF->row[at];
            cv_rect(4, 0, 232, 21, bg);
            str_cpy(b, row->size == DF_DIR ? "> " : "", sizeof b);
            str_cpy(b + str_len(b), row->name, DF_NAME);
            cv_text_fit(10, CAP_IN(M, 21), &AF_M, b, ink, bg, 220);
        } else if (i == 2u && !df.n)
            cv_text_in(0, 2, 240, &AF_M, SR_FILE_ERROR[df.err], T_ACCENT, T_BG);
        cv_blit(0, 65 + 22 * i);
    }
    cv_begin(240, 43, T_BG);
    fmt_int(b, SR_RATE[srec.quality]);
    str_cpy(b + str_len(b), " HZ / ", 8);
    str_cpy(b + str_len(b), SR_TYPE_NAMES[srec.type], 8);
    str_cpy(b + str_len(b), " / ", 4);
    fmt_int(b + str_len(b), (int32_t)(space * 1000u / SR_RATE[srec.quality]));
    str_cpy(b + str_len(b), sample_record_pads() ? " MS FREE" : " MS MAX", 9);
    cv_text_in(0, 4, 240, &AF_S, b, T_TEXT, T_BG);
    if (srec.state == SR_ERROR)
        line = "LOAD / SAVE ERROR";
    else if (!space)
        line = "THIS SLOT IS FULL";
    else if (df.err && df.n)
        line = SR_FILE_ERROR[df.err];
    else if (df.more)
        line = "TOO MANY FILES HERE: FIRST 800 SHOWN";
    cv_text_in(0, 22, 240, &AF_S, line, srec.state == SR_ERROR || !space || (df.err && df.n) ? T_ACCENT : T_MID, T_BG);
    cv_blit(0, 197);
}
#else
static int sample_record_files(void) { return 0; }
#endif

/* the slot's own sound as the take (a bank of pads: the picked pad's): 0, or -1 */
static int sample_record_slot_load(void)
{
    int rc;
    if (usr_pads[srec.slot])
        rc = sample_record_pad_load();
    else
        rc = sample_record_load();
    if (rc)
        return -1;
    sr_wave.n = 0;
    sr_wave.overview = !usr_pads[srec.slot];
    ui.force = 1;
    return 0;
}

/* a change to the take: SAVE has something to keep again */
static void sample_record_changed(void)
{
    srec.dirty = 1;
    srec.confirm = 0;
    ui.force = 1;
}

static void sample_record_retype(int32_t d)
{
    srec.type = (uint8_t)clamp((int32_t)srec.type + d, 0, SR_TYPES - 1);
    if (srec.type == SR_TONAL && srec.chop) {
        srec.chop = srec.selected = 0;
        sr_wave.n = 0;
        sr_wave.overview = 1;
    }
}

/* the take's knobs: KNOB 1 SLOT, 2 CHOP, 3 START, 4 END; OCT- held 1 TYPE, 2 SPEED, 3 REVERSE, 4 PLAY */
static void sample_record_take_knobs(const int32_t *knob, int alt, int big)
{
    uint32_t heard = sr_preview.remaining;
    sr_preview.remaining = 0;
    if (alt) {
        int32_t speed = clamp(srec.speed + knob[1], SR_SPEED_MIN, SR_SPEED_MAX);
        if (knob[0])
            sample_record_retype(knob[0]);
        if (knob[2] && (knob[2] > 0) != srec.reversed) {
            sample_record_reverse();
#if FELUCCA_USB_MIC
            sr_files_stale = 1;                         /* (the list was where it worked) */
#endif
            sr_wave.n = 0;
            heard = 1;
        }
        if (speed != srec.speed) {
            srec.speed = (int8_t)speed;
            heard = 1;
        }
        if (srec.type == SR_BOARD)
            srec.play = (uint8_t)clamp((int32_t)srec.play + knob[3], SMP_ONCE, SMP_LOOP);
        if (heard && (knob[1] || knob[2]))              /* (heard as it is now) */
            sample_preview_start(&sr_ranges[srec.selected]);
    } else {
        uint32_t length = sr_ranges[0].end - sr_ranges[0].start;
        int32_t chop = clamp((int32_t)srec.chop + knob[1], 0, 4), step = (int32_t)(SR_RATE[srec.quality] / 500u);
        srec.slot = clamp((int32_t)srec.slot + knob[0], 0, SMP_USER_SLOTS - 1);
        while (chop && length < 4u << chop)
            chop--;
        if (chop != srec.chop) {
            srec.chop = (uint8_t)chop;
            if (chop && srec.type == SR_TONAL)          /* (pieces: a key each) */
                srec.type = SR_BOARD;
            sample_record_split();
            sr_wave.n = 0;
            sr_wave.overview = 1;
        }
        if (big)                                        /* (a click: about 2 ms, OCT+ held 50) */
            step *= 25;
        if (knob[2] || knob[3]) {
            sample_record_trim(knob[2] * step, knob[3] * step);
            srec.peak_known = 0;
            srec.pad_gain = 0;
        }
        if (heard && !(knob[1] || knob[2] || knob[3]))
            sample_preview_start(&sr_ranges[srec.selected]);
    }
    if (knob[1] || knob[2] || knob[3])
        sample_record_changed();
}

/* a white key: a piece of the take (CHOP) to trim; else where the take goes, or with none open the pad and its sound */
static void sample_record_key(uint32_t i)
{
    sr_preview.remaining = 0;
    ui.force = 1;
    if (srec.state == SR_TAKE && srec.chop) {
        uint32_t first = sample_record_piece_pad(0);
        if (i < first || i >= first + sample_record_pieces())
            return;
        srec.selected = i - first + 1u;
        sr_wave.n = sr_wave.overview = 0;
        srec.confirm = 0;
    } else if (srec.state == SR_TAKE && !sample_record_unchanged()) {
        srec.pad = i;
        srec.confirm = 0;
    } else {
        sample_record_idle();
        srec.pad = i;
        if (usr_pads[srec.slot])
            (void)sample_record_slot_load();
    }
    if (srec.state == SR_TAKE)
        sample_preview_start(&sr_ranges[srec.selected]);
}

static int sample_record_input(uint32_t pressed, uint32_t notes)
{
    uint32_t rec = 1u << panel.btn[B_REC];
    uint32_t home = 1u << panel.btn[B_HOME], oct = 1u << panel.btn[B_OCTUP];
    uint32_t trim = 1u << panel.btn[B_OCTDN];
    uint32_t save = 1u << panel.btn[B_SAVE], edit = 1u << panel.btn[B_EDIT];
    if (srec.releasing) {
        if (!fm1_in.buttons && !fm1_in.notes) srec.releasing = 0;
        return 1;
    }
    if (!sample_modal) {
        uint32_t chord = fm1_in.buttons, key = chord & ~SHIFT_BIT;   /* (Skipp) SHIFT + REC records, + EDIT trims */
        if ((chord & SHIFT_BIT) && (pressed & key) && (key == rec || key == edit) && ui.home && !ui.menu && !ui.ly &&
            !ui.layer && !ui.lock && !ui.confirm && !name_on() &&
            !transport_busy() && (TSEL->eng_req == ENGI_SAMPLE || drum_track(TSEL))) {
            sh_t0 |= 3u;                           /* (SHIFT let go: no tap) */
            ui.shift = 0;
            uint32_t set = sample_record_track_slot();
            if ((chord & edit) && (set >= SMP_USER_SLOTS || !usr_nz[set])) {
                srec.releasing = 1;
                ui_message("PICK A RECORDED USR SLOT");
                return 1;
            }
            sample_record_open();
            if (chord & edit) {
                uint32_t mask = sample_record_pad_mask();
                while (usr_pads[srec.slot] && srec.pad < 15u && !(mask & (1u << SMP_PAD_KEYS[srec.pad])))
                    srec.pad++;
                if (sample_record_slot_load()) {
                    sample_record_close();
                    ui_message("SLOT CANNOT BE TRIMMED");
                }
            }
            return 1;
        }
        return 0;
    }
    if (pressed & home) {
        if (srec.state == SR_RECORD && srec.n) {         /* (Skipp) a recording isn't lost to one press: it stops, */
            fm1_irq_off();
            sample_record_stop();
            fm1_irq_on();
            ui.force = 1;
            return 1;
        }
        if (srec.state == SR_TAKE && srec.fresh && srec.confirm != 2u) {   /* .. and HOME again leaves it */
            srec.confirm = 2;
            ui.force = 1;
            return 1;
        }
        sample_record_close();
        return 1;
    }
    uint32_t leave = srec.confirm == 2u;
    if (pressed && leave) {
        srec.confirm = 0;
        ui.force = 1;
    }
    int32_t knob[4], walk = 0;
    for (uint32_t k = 0; k < NE; k++) {
        int32_t turn = fm1_enc_take(panel.enc[k]) * panel.dir[k];
        if (k >= EN_K1)
            knob[k - EN_K1] = turn;
        else
            walk += turn;
    }
    if (sr_clear) {
        if (pressed & edit) {
            sr_clear = SR_CLEAR_OFF;
            sr_screen_open = 0;
            ui.force = 1;
        } else if (pressed & save && fm1_in.buttons == save) {
            if (sample_record_clear_bank()) {
                sr_clear = SR_CLEAR_FAILED;
            } else {
                sr_clear = SR_CLEAR_OFF;
                sr_screen_open = 0;
                srec.pad = 0;
                sample_record_idle();
            }
            ui.force = 1;
        }
        return 1;
    }
    if ((srec.state == SR_IDLE || srec.state == SR_ERROR) && usr_nz[srec.slot] &&
        fm1_in.buttons == (oct | trim) && (pressed & (oct | trim))) {
        sr_clear = SR_CLEAR_CONFIRM;
        ui.force = 1;
        return 1;
    }
#if FELUCCA_USB_MIC
    sample_record_files_poll();
    if (sample_record_drive() && (pressed & rec)) {      /* nothing to record from: REC goes back to the files */
        pressed &= ~rec;
        if (srec.state == SR_TAKE) {
            sample_record_idle();
            sample_record_files_poll();
        }
    }
    if (sample_record_files() && !(fm1_in.buttons & (oct | trim))) {
        sample_record_files_input(pressed, walk);
        pressed &= ~(1u << panel.btn[B_PLAY]);
    }
#else
    (void)walk;
#endif
    if (pressed & rec) {
        fm1_irq_off();
        if (srec.state != SR_RECORD && !sample_record_input_ready(sample_record_mic_status())) {
            fm1_irq_on();
            ui.force = 1;
            return 1;
        }
        sr_preview.remaining = 0;
        if (srec.state == SR_RECORD) sample_record_stop();
        else {
            srec.limit = SR_MAX_SAMPLES;
            sample_record_start();
        }
        fm1_irq_on();
        sr_wave.n = 0;
        sr_wave.overview = 1;
        ui.force = 1;
    }
    if (srec.state == SR_RECORD && !(pressed & save))
        return 1;
    if (pressed & edit) {                                /* a piece: all of them; a take: put aside; none: the slot's */
        sr_preview.remaining = 0;
        ui.force = 1;
        if (srec.state != SR_TAKE) {
            if (sample_record_slot_load()) {
                srec.state = SR_ERROR;
                srec.fault = usr_nz[srec.slot] && !usr_pads[srec.slot] ? 3u : 2u;   /* (the line says which) */
            }
        } else if (srec.selected) {
            srec.selected = sr_wave.n = 0;
            sr_wave.overview = 1;
        } else if (srec.fresh && !leave)                 /* (not saved: it asks, as HOME) */
            srec.confirm = 2;
        else
            sample_record_idle();
        return 1;
    }
    if (pressed & save) {
        fm1_irq_off();
        sr_preview.remaining = 0;
        sample_record_stop();
        fm1_irq_on();
        ui.force = 1;
        if (!sample_record_can_save())
            return 1;
        if (sample_record_replaces() && srec.confirm != 1u) {
            srec.confirm = 1;
        } else if (srec.state != SR_TAKE) {
            if (sample_record_pads_save(0) < 0) {
                srec.state = SR_ERROR;
                srec.fault = 0;
            }
        } else if (!(sample_record_pads() ? sample_record_pads_save(sample_record_pieces()) : sample_record_save())) {
            srec.fresh = srec.from = 0;                  /* (Skipp 0.9.5, Jason's) the take stays: another cut of it to */
            srec.confirm = SR_SAVED;                     /* another key or slot, or HOME */
        } else                                           /* (nor is it lost: SAVE tries again) */
            srec.confirm = SR_FAILED;
        return 1;
    }
    if (srec.state == SR_TAKE && (pressed & (1u << panel.btn[B_SCL]))) {   /* SEL: the cut fills the screen, or all of it */
        sr_wave.overview ^= 1u;
        sr_wave.n = 0;
        ui.force = 1;
    }
    if (srec.state == SR_TAKE && ((pressed >> panel.btn[B_FX]) & 1u)) {
        sr_preview.remaining = 0;
        srec.normalize ^= 1u;
        sample_record_changed();
    }
    if (knob[0] || knob[1] || knob[2] || knob[3]) {
        if (srec.state == SR_TAKE) {
            sample_record_take_knobs(knob, (fm1_in.buttons & trim) != 0u, (fm1_in.buttons & oct) != 0u);
        } else {
            uint32_t slot = clamp((int32_t)srec.slot + knob[0], 0, SMP_USER_SLOTS - 1);
            if (slot != srec.slot) {
                uint32_t is = sample_record_slot_type(slot);
                srec.slot = slot;
                srec.type = (uint8_t)(is < SR_TYPES ? is : srec.type);   /* (Skipp: what is there) */
                srec.pad = 0;
            }
            srec.quality = clamp((int32_t)srec.quality + knob[1], 0, 2);
            sample_record_retype(knob[2]);
            if (knob[3]) {
                srec.normalize = sample_norm_pref = knob[3] > 0;
                settings_save();
            }
        }
        srec.confirm = 0;
        ui.force = 1;
    }
    if (notes && (sample_record_pads() || (srec.state == SR_TAKE && srec.chop)))
        for (uint32_t i = 0; i < 16u; i++)
            if (notes & (1u << SMP_PAD_KEYS[i])) {
                sample_record_key(i);
                return 1;
            }
    if (srec.state == SR_TAKE && ((pressed >> panel.btn[B_PLAY]) & 1u)) {
        if (sr_preview.remaining)
            sr_preview.remaining = 0;
        else
            sample_preview_start(&sr_ranges[srec.selected]);
        ui.force = 1;
    }
    return 1;
}

/* (Skipp) the LEDs in here (ui_input.c ui_leds): the buttons that do something now, bit B_*, by sample_record_input's
 * own conditions; *pads: the keys that pick or play a pad, *full: those with a sound */
static uint32_t sample_record_can(uint32_t *pads, uint32_t *full)
{
    uint32_t can = 1u << B_HOME, idle = srec.state == SR_IDLE || srec.state == SR_ERROR, take = srec.state == SR_TAKE, i;
    int drive = 0;
    *pads = *full = 0;
    if (srec.releasing)
        return 0;
    if (sr_clear)
        return can | 1u << B_SAVE | 1u << B_EDIT;
    if (srec.state == SR_RECORD)
        return can | 1u << B_REC | 1u << B_SAVE;
#if FELUCCA_USB_MIC
    drive = sample_record_drive();
    if (sample_record_files() && df.n)
        can |= 1u << B_PLAY;
#endif
    if (drive ? take : sample_record_input_ready(sample_record_mic_status()))
        can |= 1u << B_REC;                             /* (a drive: back to its files) */
    if (idle && usr_nz[srec.slot])                      /* both: the bank's samples deleted; EDIT loads it */
        can |= 1u << B_OCTDN | 1u << B_OCTUP | 1u << B_EDIT;
    if (sample_record_can_save())
        can |= 1u << B_SAVE;
    if (take)                                           /* (OCT+ held: START and END in big steps; OCT-: the other knobs) */
        can |= 1u << B_PLAY | 1u << B_FX | 1u << B_OCTUP | 1u << B_OCTDN | 1u << B_EDIT | 1u << B_SCL;
    if (take && srec.chop)
        for (i = 0; i < sample_record_pieces(); i++)
            *full |= 1u << SMP_PAD_KEYS[sample_record_piece_pad(i)];
    else if (sample_record_pads())
        *full = sample_record_pad_mask();
    if (sample_record_pads())
        for (i = 0; i < 16u; i++)
            *pads |= 1u << SMP_PAD_KEYS[i];
    *full &= *pads;
    return can;
}

/* Decode once per view. Each column keeps both peaks, including short transients. */
static void sample_record_wave(const sr_range_t *cut, uint32_t n)
{
    uint32_t start = 0, end = n, pos = 0;
    int32_t pcm[2] = {srec.seed[0], srec.seed[1]};
    if (sr_wave.n == n && sr_wave.pad == srec.selected &&
        cut->start >= sr_wave.start && cut->end <= sr_wave.end)
        return;
    if (!srec.selected && !sr_wave.overview) {
        start = cut->start;
        end = cut->end;
    } else if (srec.selected && !sr_wave.overview) {
        uint32_t margin = (cut->end - cut->start) / 2u + 1u;
        start = cut->start > margin ? cut->start - margin : 0u;
        end = (uint32_t)clamp(cut->end + margin, 1, n);
    }
    while (pos < start) {
        adpcm_data_next(SR_DATA, &pos, pcm);
        if (!(pos & 4095u))
            fm1_wdt_feed();
    }
    for (uint32_t x = 0; x < SR_WAVE_W; x++) {
        uint32_t edge = start + (end - start) * (x + 1u) / SR_WAVE_W;
        int32_t lo = pcm[0], hi = pcm[0];
        while (pos < edge) {
            adpcm_data_next(SR_DATA, &pos, pcm);
            if (pcm[0] < lo) lo = pcm[0];
            if (pcm[0] > hi) hi = pcm[0];
        }
        sr_wave.lo[x] = (int16_t)lo;
        sr_wave.hi[x] = (int16_t)hi;
        fm1_wdt_feed();
    }
    sr_wave.n = n;
    sr_wave.pad = srec.selected;
    sr_wave.start = start;
    sr_wave.end = end;
}

/* where the take goes: KEY 3, KEYS 1-8, a kit's CLAP or CLAP 2 */
static void sample_record_where(char *b)
{
    uint32_t n = sample_record_pieces(), pad = sample_record_piece_pad(srec.selected ? srec.selected - 1u : 0u);
    if (srec.state == SR_TAKE && n > 1u && !srec.selected) {
        str_cpy(b, "KEYS ", 8);
        fmt_int(b + 5, (int32_t)pad + 1);
        str_cpy(b + str_len(b), "-", 2);
        fmt_int(b + str_len(b), (int32_t)(pad + n));
    } else if (srec.type == SR_DRUM) {
        str_cpy(b, DRUM_LANE_NAMES[pad & 7u], 8);
        str_cpy(b + str_len(b), pad > 7u ? " 2" : "", 3);
    } else {
        str_cpy(b, "KEY ", 8);
        fmt_int(b + 4, (int32_t)pad + 1);
    }
}

static void sample_record_header(uint32_t trim)
{
    char b[32] = "T1  >  USR1";
    cv_begin(240, trim ? 86 : 65, T_BG);
    const char *title = trim ? "SAMPLE TRIM" : "USB SAMPLE";
    if (sample_record_files())
        title = "USB DRIVE";
    if (trim && srec.name[0]) {
        memcpy(b, srec.name, 8);
        b[8] = 0;
        cv_text_in(0, 12, 240, &AF_M, b, T_THEME, T_BG);
        str_cpy(b, "T1  >  USR1", sizeof b);
    } else
        cv_text_in(0, 12, 240, &AF_M, title, T_THEME, T_BG);
    b[1] = (char)('1' + srec.track);
    b[10] = (char)('1' + srec.slot);
    if (!trim && sample_record_pads() && sample_record_files()) {
        str_cpy(b + 11, "  ", 4);
        sample_record_where(b + 13);
    }
    cv_text_in(0, 40, trim || !sample_record_files() ? 240 : 170, &AF_M, b, T_TEXT, T_BG);
    cv_text_in(174, 42, 62, &AF_S, trim ? (srec.normalize ? "FX NORM ON" : "FX NORM OFF") :
               (srec.normalize ? "NORM ON" : "NORM OFF"), srec.normalize ? T_THEME : T_MID, T_BG);
    if (trim) {
        str_cpy(b, SR_TYPE_NAMES[srec.type], 8);
        if (sample_record_pads()) {
            str_cpy(b + str_len(b), " / ", 4);
            sample_record_where(b + str_len(b));
        }
        cv_text_in(0, 61, 240, &AF_M, b, T_TEXT, T_BG);
    }
    cv_blit(0, 0);
}

static void sample_record_trim_wave(const sr_range_t *cut)
{
    sample_record_wave(cut, srec.n);
    uint32_t gain = sample_record_norm_gain();
    uint32_t span = sr_wave.end - sr_wave.start;
    uint32_t left = (cut->start - sr_wave.start) * (SR_WAVE_W - 1u) / span;
    uint32_t right = (cut->end - sr_wave.start) * (SR_WAVE_W - 1u) / span;
    if (right - left < 2u) {
        if (left > SR_WAVE_W - 3u) left = SR_WAVE_W - 3u;
        right = left + 2u;
    }
    cv_begin(240, SR_WAVE_H, T_BG);
    cv_rect(12, 0, SR_WAVE_W, SR_WAVE_H, T_SURF);
    cv_rect(12 + left, 0, right - left + 1u, SR_WAVE_H, T_TINT);
    cv_rect(12, SR_WAVE_H / 2, SR_WAVE_W, 1, T_LINE);
    for (uint32_t x = 0; x < SR_WAVE_W; x++)
        cv_line(12 + x, SR_WAVE_H / 2 - smp_normalize(sr_wave.hi[x], gain) * 42 / 32768,
                12 + x, SR_WAVE_H / 2 - smp_normalize(sr_wave.lo[x], gain) * 42 / 32768,
                x >= left && x <= right ? T_TEXT : T_DIM);
    for (uint32_t i = 1; !srec.selected && i < sample_record_pieces(); i++)    /* (CHOP: where it cuts) */
        cv_rect(12 + (int)((sample_record_piece(i)->start - sr_wave.start) * (SR_WAVE_W - 1u) / span), 0, 2, SR_WAVE_H, T_ACCENT);
    cv_rect(12 + left, 0, 2, SR_WAVE_H, T_THEME);
    cv_rect(12 + (right < SR_WAVE_W - 1u ? right : SR_WAVE_W - 2u), 0, 2, SR_WAVE_H, T_ACCENT);
    cv_blit(0, 86);
}

/* a knob's cell in the take: its name over its value */
static void sample_record_cell(uint32_t k, uint32_t n, const char *name, const char *v, uint16_t c)
{
    int w = 236 / (int)n, x = 2 + w * (int)k;
    cv_text_in(x, 3, w, &AF_S, name, c, T_BG);
    cv_text_in(x, 18, w, &AF_M, v, T_TEXT, T_BG);
}

static void sample_record_ms(char *b, uint32_t at)      /* as it plays: SPEED counts */
{
    fmt_int(b, (int32_t)(((uint64_t)at << 16) / sample_record_rate() * 1000u / 44100u));
    str_cpy(b + str_len(b), " MS", 4);
}

static void sample_record_percent(char *b)
{
    fmt_int(b, (int32_t)((pow2_q16(srec.speed * 16) * 100u + 32768u) >> 16));
    str_cpy(b + str_len(b), "%", 2);
}

static void sample_record_trim_labels(const sr_range_t *cut, int alt)
{
    char b[40], v[12];
    const char *line;
    cv_begin(240, 64, T_BG);
    sample_record_percent(v);
    if (alt) {
        sample_record_cell(0, 4, "K1 TYPE", SR_TYPE_NAMES[srec.type], T_THEME);
        sample_record_cell(1, 4, "K2 SPEED", v, T_THEME);
        sample_record_cell(2, 4, "K3 REVERSE", srec.reversed ? "ON" : "OFF", T_THEME);
        sample_record_cell(3, 4, "K4 PLAY", srec.type == SR_BOARD ? SR_PLAY_NAMES[srec.play] : srec.type == SR_DRUM ? "HIT" :
                           "KEYS", srec.type == SR_BOARD ? T_THEME : T_MID);
    } else {
        fmt_int(b, (int32_t)sample_record_pieces());
        sample_record_cell(0, 3, "K2 CHOP", srec.chop ? b : "OFF", T_MID);
        sample_record_ms(b, cut->start);
        sample_record_cell(1, 3, "K3 START", b, T_THEME);
        sample_record_ms(b, cut->end);
        sample_record_cell(2, 3, "K4 END", b, T_ACCENT);
    }
    line = alt ? srec.type == SR_BOARD && srec.play == SMP_HELD ? "PLAYS WHILE THE KEY IS HELD" :
                 srec.type == SR_BOARD && srec.play == SMP_LOOP ? "GOES ROUND WHILE THE KEY IS HELD" :
                 srec.type == SR_BOARD ? "EACH KEY A SOUND, PLAYED TO ITS END" :
                 srec.type == SR_DRUM ? "HITS FOR THE 8 DRUM LANES, TWO EACH" : "ONE SOUND, THE KEYS PLAY IT IN TUNE" :
           srec.selected ? "SEL: ZOOM   EDIT: ALL PIECES" : "SEL: ZOOM   HOLD OCT-: MORE KNOBS";
    if (!alt && !srec.selected && (srec.speed || srec.reversed || (srec.type == SR_BOARD && srec.play))) {
        str_cpy(b, v, sizeof b);                         /* (what OCT-'s knobs have set) */
        str_cpy(b + str_len(b), srec.reversed ? "  REVERSED" : "", 12);
        str_cpy(b + str_len(b), srec.type == SR_BOARD && srec.play ? "  " : "", 4);
        str_cpy(b + str_len(b), srec.type == SR_BOARD && srec.play ? SR_PLAY_NAMES[srec.play] : "", 8);
        line = b;
    }
    cv_text_in(0, 36, 240, &AF_S, line, T_TEXT, T_BG);
    line = srec.confirm == 2u ? "NOT SAVED! AGAIN: LEAVE IT" :
           srec.confirm == SR_FAILED ? "WRITE FAILED / SAVE: TRY AGAIN" :
           srec.confirm == SR_SAVED ? (sample_record_pads() && !srec.chop ? "SAVED! NEXT CUT: TAP ITS KEY, TRIM" : "SAVED! K1: SLOT FOR ANOTHER CUT") :
           srec.confirm ? (sample_record_pads() && usr_pads[srec.slot] ? "SAVE AGAIN: REPLACE WHAT IS THERE" : "SAVE AGAIN: REPLACE THE SLOT") :
           !sample_record_fits() ? "NO ROOM IN THIS SLOT: CUT IT SHORTER" :
           sr_preview.remaining ? "PLAY: STOP" :
           srec.clipped ? "FILE CUT TO FIT   SAVE: KEEP" :
           srec.chop && !srec.selected ? "WHITE KEY: A PIECE   SAVE: KEEP ALL" :
           !sample_record_can_save() ? "PLAY: HEAR   EDIT: BACK" :
           sample_record_pads() && !srec.chop ? "WHITE KEY: WHERE   SAVE: KEEP" : "PLAY: HEAR   SAVE: KEEP   EDIT: BACK";
    cv_text_in(0, 50, 240, &AF_S, line, srec.confirm || !sample_record_fits() ? T_ACCENT : T_MID, T_BG);
    cv_blit(0, 176);
}

static void sample_record_pad_grid(uint32_t ready)
{
    uint32_t used = sample_record_pad_mask();
    char b[8];
    cv_begin(240, 72, T_BG);
    for (uint32_t i = 0; i < 16u; i++) {
        int x = 4 + 29 * (i % 8u), y = 1 + 18 * (i / 8u);
        int filled = (used & (1u << SMP_PAD_KEYS[i])) != 0;
        uint16_t bg = srec.pad == i ? T_THEME : filled ? T_TINT : T_SURF;
        cv_rect(x, y, 27, 15, bg);
        if (srec.type == SR_DRUM) {
            str_cpy(b, DRUM_LANE_ABBR[i & 7u], 4);
            str_cpy(b + 2, i > 7u ? "2" : "", 2);
        } else
            fmt_int(b, (int32_t)i + 1);
        cv_text_in(x, y, 27, &AF_S, b, srec.pad == i ? T_BG : T_TEXT, bg);
        if (filled)
            cv_rect(x + 3, y + 13, 21, 1, srec.pad == i ? T_BG : T_THEME);
    }
    cv_text_in(0, 40, 240, &AF_S, sample_record_can_save() ? (srec.type == SR_DRUM ? "SAVE: MAKE THIS BOARD A DRUM KIT" :
               "SAVE: MAKE THIS KIT A BOARD") : ready ? "WHITE KEY: SELECT / REC: START-STOP" :
               "WHITE KEY: SELECT / HOME: EXIT", T_TEXT, T_BG);
    cv_text_in(0, 57, 240, &AF_S, "K1 SLOT  K2 RATE  K3 TYPE  K4 NORM", T_TEXT, T_BG);
    cv_blit(0, 168);
}

static void sample_record_draw(void)
{
    static struct {
        uint32_t last, meter, ms;
        int32_t mic_detail;
        sr_range_t cut;
        uint32_t what;                                  /* the take or the choices: any change draws the text again */
        uint8_t state, preview, usb, mic, selected, overview, normalize, clear, clear_hint, files, alt, pads;
    } shown;
    if (sr_clear) {
        if (shown.clear != sr_clear || !sr_screen_open) {
            char title[] = "CLEAR USR1?";
            title[9] = (char)('1' + srec.slot);
            cv_begin(240, 90, T_BG);
            cv_text_in(0, 22, 240, &AF_M, title, T_ACCENT, T_BG);
            cv_text_in(0, 49, 240, &AF_S, sr_clear == SR_CLEAR_FAILED ? "FLASH ERASE FAILED" :
                       "DELETES ALL SAMPLES IN THIS SLOT", T_TEXT, T_BG);
            cv_blit(0, 65);
            cv_begin(240, 85, T_BG);
            cv_text_in(0, 6, 240, &AF_M, sr_clear == SR_CLEAR_FAILED ? "SAVE: RETRY" : "SAVE: DELETE SAMPLES", T_TEXT, T_BG);
            cv_text_in(0, 34, 240, &AF_M, "EDIT: CANCEL", T_MID, T_BG);
            cv_blit(0, 155);
        }
        shown.clear = sr_clear;
        ui.force = 0;
        return;
    }
    shown.clear = SR_CLEAR_OFF;
    uint32_t state = srec.state, trim = state == SR_TAKE, usb = srec.usb_on;
    uint8_t clear_hint = (state == SR_IDLE || state == SR_ERROR) && usr_nz[srec.slot];
    uint32_t mic = sample_record_mic_status(), ready = sample_record_input_ready(mic);
    int32_t mic_detail = sample_record_mic_detail();
    uint32_t rate = SR_RATE[srec.quality], playing = sr_preview.remaining != 0u;
    uint8_t alt = trim && ((fm1_in.buttons >> panel.btn[B_OCTDN]) & 1u);
    uint32_t what = srec.slot | srec.type << 2 | srec.chop << 4 | srec.selected << 7 | srec.pad << 12 | srec.quality << 16 |
                    srec.play << 18 | srec.reversed << 20 | (uint32_t)srec.confirm << 21 | (uint32_t)srec.dirty << 24 |
                    (uint32_t)srec.normalize << 25 | (uint32_t)(srec.speed + 32) << 26;
    int full = !sr_screen_open || trim != (shown.state == SR_TAKE) || shown.pads != sample_record_pads() ||
               shown.files != sample_record_files();
    int turned = full || shown.what != what;
    char b[32];
    if (turned)
        sample_record_header(trim);
    if (trim) {
        const sr_range_t *cut = &sr_ranges[srec.selected];
        int wave = full || sr_wave.n != srec.n || shown.selected != srec.selected || shown.overview != sr_wave.overview ||
                   shown.normalize != srec.normalize ||
                   shown.cut.start != cut->start || shown.cut.end != cut->end;
        if (wave)
            sample_record_trim_wave(cut);
        if (wave || turned || shown.preview != playing || shown.alt != alt)
            sample_record_trim_labels(cut, alt);
        shown.cut = *cut;
#if FELUCCA_USB_MIC
    } else if (sample_record_files()) {
        if (full || ui.force) {
            sample_record_header(0);
            sample_record_files_draw();
        }
#endif
    } else {
        if (full || shown.state != state || shown.usb != usb || shown.mic != mic ||
            turned) {
            const char *status = !ready ? "USB INPUT OFF" : usb ? "READY TO SAMPLE" : "NO SOUND ON USB YET";
            if (mic)
                status = sample_record_status_name(mic);
            if (state == SR_RECORD)
                status = usb ? "RECORDING" : "WAITING FOR USB";
            else if (state == SR_ERROR)
                status = srec.fault == 2u ? "THIS SLOT IS EMPTY" : srec.fault == 3u ? "SLOT CANNOT BE TRIMMED" :
                         srec.fault ? "USB ERROR: TRY AGAIN" : "SAVE FAILED: TRY AGAIN";
            else if (sample_record_pads() && !sample_record_pad_space())
                status = "THIS SLOT IS FULL";
            cv_begin(240, 59, T_BG);
            cv_text_in(0, 5, 240, &AF_M, status, T_ACCENT, T_BG);
            fmt_int(b, (int32_t)rate);
            str_cpy(b + str_len(b), " HZ / ", 8);
            str_cpy(b + str_len(b), SR_TYPE_NAMES[srec.type], 8);
            cv_text_in(0, 36, 240, &AF_M, b, T_TEXT, T_BG);
            cv_blit(0, 65);
        }
        if (turned || shown.state != state ||
            shown.clear_hint != clear_hint || fm1_ms - shown.last >= 100u) {
            uint32_t meter = srec.meter, w = meter * 220u / 32768u;
            uint32_t space = sample_record_pads() && state != SR_RECORD ? sample_record_pad_space() : SR_MAX_SAMPLES;
            uint32_t ms = (state == SR_RECORD ? srec.n : space) * 1000u / rate;
            if (full || shown.state != state || shown.ms != ms || shown.meter != w || shown.clear_hint != clear_hint) {
                cv_begin(240, 44, T_BG);
                fmt_int(b, (int32_t)ms);
                str_cpy(b + str_len(b), state == SR_RECORD ? " MS" : sample_record_pads() ? " MS FREE" : " MS MAX", 9);
                cv_text_in(0, clear_hint ? 0 : 5, 240, &AF_M, b, T_TEXT, T_BG);
                if (clear_hint) {
                    cv_rect(10, 17, 220, 15, T_SURF);
                    cv_text_in(10, CAP_IN(S, 15) + 17, 220, &AF_S, "CLEAR SLOT: HOLD OCT-, TAP OCT+", T_TEXT, T_SURF);
                }
                cv_rect(10, 34, 220, 5, T_MID);
                cv_rect(10, 34, w, 5, T_ACCENT);
                cv_blit(0, 124);
                shown.ms = ms;
                shown.meter = w;
            }
            srec.meter = meter * 3u / 4u;
            shown.last = fm1_ms;
        }
        if (sample_record_pads()) {
            if (turned || shown.mic != mic || shown.state != state)
                sample_record_pad_grid(ready);
        } else if (turned || shown.mic != mic || shown.mic_detail != mic_detail) {
            cv_begin(240, 72, T_BG);
            cv_text_in(0, 5, 240, &AF_S, "K1 SLOT  K2 RATE  K3 TYPE  K4 NORM", T_TEXT, T_BG);
            const char *hint = ready ? "REC: START / STOP   EDIT: LOAD SLOT" :
                               mic ? "MENU > AUDIO > SAMPLE IN" : "MENU > AUDIO > USB AUDIO";
            if (sample_record_drive() && mic == USB_MIC_WAIT)
                hint = "NEEDS A POWERED HUB OR CABLE";
            if (mic_detail != USB_MIC_NO_DETAIL) {
                if (mic_detail < 0)
                    hint = sample_record_status_name((uint32_t)-mic_detail);
                else {
                    fmt_int(b, mic_detail);
                    str_cpy(b + str_len(b), " BYTES READ", 12);
                    hint = b;
                }
            }
            cv_text_in(0, 25, 240, &AF_S, hint, T_TEXT, T_BG);
            cv_text_in(0, 45, 240, &AF_S, ready ? "MASTER: MONITOR   HOME: EXIT" :
                       "HOME: EXIT", T_TEXT, T_BG);
            cv_blit(0, 168);
        }
    }
    shown.state = (uint8_t)state;
    shown.usb = (uint8_t)usb;
    shown.mic = (uint8_t)mic;
    shown.mic_detail = mic_detail;
    shown.selected = srec.selected;
    shown.preview = (uint8_t)playing;
    shown.overview = sr_wave.overview;
    shown.normalize = srec.normalize;
    shown.pads = (uint8_t)sample_record_pads();
    shown.what = what;
    shown.alt = alt;
    shown.clear_hint = clear_hint;
    shown.files = (uint8_t)sample_record_files();
    sr_screen_open = 1;
    ui.force = 0;
}
#endif
