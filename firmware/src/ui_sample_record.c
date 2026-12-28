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

static int sample_record_pad_fitted(void)
{
    const sr_range_t *cut = &sr_ranges[0];
    return !sr_wave.overview && sr_wave.n == srec.n &&
           sr_wave.start == cut->start && sr_wave.end == cut->end &&
           (cut->start || cut->end != srec.n);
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

#define SR_SAVED 3u                              /* srec.confirm: saved, nothing changed since (1: SAVE again, 2: HOME again) */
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

static void sample_record_pad_idle(void)
{
    sr_preview.remaining = 0;
    srec.n = srec.meter = srec.fault = srec.pad_dirty = srec.pad_pending = srec.fresh = srec.confirm = 0;
    srec.normalize = sample_norm_pref;
    srec.state = SR_IDLE;
    sr_wave.n = sr_wave.overview = 0;
    ui.force = 1;
}

static void sample_record_open(void)
{
    uint32_t i, set = (uint32_t)TSEL->p[P_E0];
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
    srec.slot = set >= SMP_NSETS && set < SMP_NALL ? (uint8_t)(set - SMP_NSETS) : 0u;
    srec.n = srec.meter = srec.confirm = srec.fault = srec.fresh = 0;
    srec.pad = srec.pad_dirty = srec.pad_pending = 0;
    srec.pad_mode = usr_pads[srec.slot];
    srec.limit = SR_MAX_SAMPLES;
    srec.quality = srec.slices = srec.selected = 0;
    srec.normalize = sample_norm_pref;
    sr_wave.n = sr_wave.overview = 0;
    srec.state = SR_IDLE;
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
    uint32_t min = !srec.selected && srec.slices ? 16u : 1u;
    uint32_t lo = srec.selected ? whole->start : 0u;
    uint32_t hi = srec.selected ? whole->end : srec.n;
    r->start = clamp((int32_t)r->start + start, lo, r->end - min);
    if (start && r->start > lo && r->start < r->end - min)      /* (all the way out: the very first, or last, sample) */
        r->start = clamp(sample_record_snap(r->start, start, lo, r->end - min), lo, r->end - min);
    r->end = clamp((int32_t)r->end + end, r->start + min, hi);
    if (end && r->end < hi && r->end > r->start + min)
        r->end = clamp(sample_record_snap(r->end - 1u, end, r->start + min - 1u, hi) + 1u, r->start + min, hi);
    if (!srec.selected && srec.slices)
        for (uint32_t i = 1; i <= 16u; i++) {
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
    srec.limit = srec.pad_mode ? sample_record_pad_space() : SR_MAX_SAMPLES;
    if (!srec.limit)
        return;                                         /* (the line below the list says why) */
    srec.pad_dirty = 0;
    sr_preview.remaining = 0;
    sample_record_files_tick(0);
    df.err = (uint8_t)df_load(df.cur, sample_record_files_tick);
    sr_wave.n = 0;
    sr_wave.overview = srec.pad_mode;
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
    uint32_t space = srec.pad_mode ? sample_record_pad_space() : SR_MAX_SAMPLES;
    const char *line = "PLAY: OPEN   EDIT: LOAD BANK   HOME: EXIT";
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
    str_cpy(b + str_len(b), srec.pad_mode ? " HZ / PADS / " : srec.slices ? " HZ / 16 SLICES / " : " HZ / WHOLE / ", 20);
    fmt_int(b + str_len(b), (int32_t)(space * 1000u / SR_RATE[srec.quality]));
    str_cpy(b + str_len(b), " MS MAX", 8);
    cv_text_in(0, 4, 240, &AF_S, b, T_TEXT, T_BG);
    if (srec.state == SR_ERROR)
        line = "LOAD / SAVE ERROR";
    else if (!space)
        line = usr_nz[srec.slot] && !usr_pads[srec.slot] ? "CLEAR BANK FOR PADS: HOLD OCT-, TAP OCT+" : "PAD BANK FULL";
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
            !transport_busy() && TSEL->eng_req == ENGI_SAMPLE) {
            sh_t0 |= 3u;                           /* (SHIFT let go: no tap) */
            ui.shift = 0;
            uint32_t set = (uint32_t)TSEL->p[P_E0] - SMP_NSETS;
            if ((chord & edit) && (set >= SMP_USER_SLOTS || !usr_nz[set])) {
                srec.releasing = 1;
                ui_message("PICK A RECORDED USR BANK");
                return 1;
            }
            sample_record_open();
            if (chord & edit) {
                int rc;
                if (srec.pad_mode) {
                    uint32_t mask = sample_record_pad_mask();
                    while (srec.pad < 15u && !(mask & (1u << SMP_PAD_KEYS[srec.pad])))
                        srec.pad++;
                    rc = sample_record_pad_load();
                } else
                    rc = sample_record_load();
                if (rc) {
                    sample_record_close();
                    ui_message("BANK CANNOT BE TRIMMED");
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
    if (pressed && srec.confirm == 2u) {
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
                sample_record_pad_idle();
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
        if (srec.state == SR_TAKE && !srec.pad_pending) {
            sample_record_pad_idle();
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
        uint32_t limit = srec.pad_mode ? sample_record_pad_space() : SR_MAX_SAMPLES;
        fm1_irq_off();
        if (srec.state != SR_RECORD && (srec.pad_pending || !limit ||
            !sample_record_input_ready(sample_record_mic_status()))) {
            fm1_irq_on();
            ui.force = 1;
            return 1;
        }
        sr_preview.remaining = 0;
        if (srec.state == SR_RECORD) sample_record_stop();
        else {
            srec.limit = limit;
            srec.pad_dirty = 0;
            sample_record_start();
        }
        fm1_irq_on();
        sr_wave.n = 0;
        sr_wave.overview = srec.pad_mode;
        ui.force = 1;
    }
    if (pressed & edit) {
        if (srec.pad_mode) {
            if (srec.state != SR_RECORD && !srec.pad_pending)
                sample_record_pad_idle();
            return 1;
        }
        if (srec.selected)
            sr_preview.remaining = 0;
        if (srec.state == SR_IDLE || srec.state == SR_ERROR) {
            sr_wave.n = sr_wave.overview = 0;
            if (sample_record_load()) {
                srec.state = SR_ERROR;
                srec.fault = usr_nz[srec.slot] ? 3u : 2u;   /* (the line says which) */
            }
        }
        srec.selected = 0;
        ui.force = 1;
    }
    if (pressed & save) {
        fm1_irq_off();
        sr_preview.remaining = 0;
        sample_record_stop();
        fm1_irq_on();
        if (srec.pad_mode) {
            if (srec.pad_pending || sample_record_pad_can_save()) {
                if (!sample_record_pad_save())
                    sample_record_pad_idle();
                else if (!srec.pad_pending)
                    srec.state = SR_ERROR;
                ui.force = 1;
            }
            return 1;
        } else if (srec.state == SR_TAKE && srec.n) {
            if (!sr_ranges[16].end)
                sample_record_split();
            if (srec.n < 16u)
                srec.slices = 0;
            if (usr_nz[srec.slot] && srec.confirm != 1u) {
                srec.confirm = 1;
                ui.force = 1;
            } else if (!sample_record_save()) {
                srec.fresh = 0;                          /* (Skipp 0.9.5, Jason's) the take stays: another cut of it into */
                srec.confirm = SR_SAVED;                 /* another slot, or HOME */
                ui.force = 1;
            } else {
                srec.state = SR_ERROR;
                ui.force = 1;
            }
        }
    }
    if (srec.state == SR_RECORD || srec.pad_pending)
        return 1;
    if (srec.pad_mode && srec.state == SR_TAKE && (pressed & (1u << panel.btn[B_SCL]))) {
        sr_wave.overview = sample_record_pad_fitted();
        sr_wave.n = 0;
        ui.force = 1;
    }
    if (!srec.pad_mode && srec.state == SR_TAKE && !sr_ranges[16].end)
        sample_record_split();
    if (srec.state == SR_TAKE && ((pressed >> panel.btn[B_FX]) & 1u)) {
        sr_preview.remaining = 0;
        srec.normalize ^= 1u;
        if (srec.pad_mode)
            srec.pad_dirty = 1;
        srec.confirm = 0;
        ui.force = 1;
    }
    if (srec.state == SR_TAKE && (pressed & trim) && srec.selected) {
        sr_wave.overview ^= 1u;
        sr_wave.n = 0;
        ui.force = 1;
    }
    if (knob[0] || knob[1] || knob[2] || knob[3]) {
        if (srec.state == SR_TAKE) {
            if (!srec.pad_mode)
                srec.slot = clamp((int32_t)srec.slot + knob[0], 0, SMP_USER_SLOTS - 1);
            if (knob[1] || knob[2] || knob[3])
                sr_preview.remaining = 0;
            uint32_t length = sr_ranges[0].end - sr_ranges[0].start;
            uint8_t slices = clamp((int32_t)srec.slices + knob[1], 0, length >= 16u);
            if (!srec.pad_mode && slices != srec.slices) {
                srec.slices = slices;
                sample_record_split();
            }
            int32_t step = (int32_t)(SR_RATE[srec.quality] / 500u); /* about 2 ms per detent */
            if (fm1_in.buttons & oct)
                step *= 25;
            sr_range_t before = sr_ranges[0];
            sample_record_trim(knob[2] * step, knob[3] * step);
            if (srec.pad_mode && (before.start != sr_ranges[0].start || before.end != sr_ranges[0].end)) {
                srec.pad_dirty = 1;
                srec.peak_known = 0;
                srec.pad_gain = 0;
            }
        } else {
            uint32_t slot = clamp((int32_t)srec.slot + knob[0], 0, SMP_USER_SLOTS - 1);
            if (slot != srec.slot) {
                srec.slot = slot;
                srec.pad_mode = usr_pads[slot] || (srec.pad_mode && !usr_nz[slot]);   /* (Skipp: what is there) */
                srec.pad = 0;
            }
            srec.quality = clamp((int32_t)srec.quality + knob[1], 0, 2);
            int32_t mode = clamp((srec.pad_mode ? 2 : srec.slices) + knob[2], 0, 2);
            srec.pad_mode = mode == 2;
            srec.slices = mode == 1;
            if (knob[3]) {
                srec.normalize = sample_norm_pref = knob[3] > 0;
                settings_save();
            }
        }
        srec.confirm = 0;
        ui.force = 1;
    }
    if (srec.pad_mode && notes) {
        for (uint32_t i = 0; i < 16u; i++) {
            if (!(notes & (1u << SMP_PAD_KEYS[i])))
                continue;
            if (srec.state == SR_TAKE && (srec.pad_dirty || i == srec.pad)) {
                if (i == srec.pad)
                    sample_preview_start(&sr_ranges[0]);
                return 1;
            }
            sample_record_pad_idle();
            srec.pad = i;
            if (!sample_record_pad_load())
                sample_preview_start(&sr_ranges[0]);
            return 1;
        }
    }
    if (srec.state == SR_TAKE && srec.slices && notes)
        for (uint32_t i = 0; i < 16u; i++)
            if (notes & (1u << SMP_PAD_KEYS[i])) {
                sr_preview.remaining = 0;
                srec.selected = i + 1u;
                sample_preview_start(&sr_ranges[srec.selected]);
                ui.force = 1;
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
    if (srec.pad_pending)
        return can | 1u << B_SAVE;
#if FELUCCA_USB_MIC
    drive = sample_record_drive();
    if (sample_record_files() && df.n)
        can |= 1u << B_PLAY;
#endif
    if (drive ? take : sample_record_input_ready(sample_record_mic_status()) &&
                       (!srec.pad_mode || sample_record_pad_space()))
        can |= 1u << B_REC;                             /* (a drive: back to its files) */
    if (idle && usr_nz[srec.slot])                      /* both: the bank's samples deleted; EDIT loads it */
        can |= 1u << B_OCTDN | 1u << B_OCTUP | (srec.pad_mode ? 0u : 1u << B_EDIT);
    if (take) {
        can |= 1u << B_PLAY | 1u << B_FX | 1u << B_OCTUP;   /* (OCT+ held: START and END in big steps) */
        if (srec.pad_mode ? sample_record_pad_can_save() : srec.n != 0u)
            can |= 1u << B_SAVE;
        can |= srec.pad_mode ? 1u << B_EDIT | 1u << B_SCL : srec.selected ? 1u << B_EDIT | 1u << B_OCTDN : 0u;
    }
    if (srec.pad_mode || (take && srec.slices))
        for (i = 0; i < 16u; i++)
            *pads |= 1u << SMP_PAD_KEYS[i];
    *full = srec.pad_mode ? sample_record_pad_mask() & *pads : *pads;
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
    if (srec.pad_mode && !sr_wave.overview) {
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

static void sample_record_header(uint32_t trim)
{
    char b[24] = "T1  >  USR1";
    cv_begin(240, trim ? 86 : 65, T_BG);
    const char *title = trim ? "SAMPLE TRIM" : srec.pad_mode ? "USB PADS" : "USB SAMPLE";
    if (sample_record_files())
        title = "USB DRIVE";
    if (trim && srec.name[0] && !srec.pad_mode) {
        memcpy(b, srec.name, 8);
        b[8] = 0;
        cv_text_in(0, 12, 240, &AF_M, b, T_THEME, T_BG);
        str_cpy(b, "T1  >  USR1", sizeof b);
    } else
        cv_text_in(0, 12, 240, &AF_M, title, T_THEME, T_BG);
    b[1] = (char)('1' + srec.track);
    b[10] = (char)('1' + srec.slot);
    if (!trim && srec.pad_mode && sample_record_files()) {
        str_cpy(b + 11, "  P", 4);
        fmt_int(b + 14, srec.pad + 1);
    }
    cv_text_in(0, 40, 240, &AF_M, b, T_TEXT, T_BG);
    cv_text_in(174, 42, 62, &AF_S, trim ? (srec.normalize ? "FX NORM ON" : "FX NORM OFF") :
               (srec.normalize ? "NORM ON" : "NORM OFF"), srec.normalize ? T_THEME : T_MID, T_BG);
    if (trim) {
        if (srec.selected || srec.pad_mode) {
            str_cpy(b, "PAD ", sizeof b);
            fmt_int(b + 4, srec.pad_mode ? srec.pad + 1u : srec.selected);
            str_cpy(b + str_len(b), " / 16", 7);
        } else {
            str_cpy(b, srec.slices ? "WHOLE / 16 PADS" : "WHOLE SAMPLE", sizeof b);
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
    cv_rect(12 + left, 0, 2, SR_WAVE_H, T_THEME);
    cv_rect(12 + (right < SR_WAVE_W - 1u ? right : SR_WAVE_W - 2u), 0, 2, SR_WAVE_H, T_ACCENT);
    cv_blit(0, 86);
}

static void sample_record_trim_labels(const sr_range_t *cut, uint32_t rate)
{
    char b[24];
    cv_begin(240, 64, T_BG);
    cv_text_in(12, 3, 106, &AF_S, "K3 START", T_THEME, T_BG);
    cv_text_in(122, 3, 106, &AF_S, "K4 END", T_ACCENT, T_BG);
    fmt_int(b, (int32_t)(cut->start * 1000u / rate));
    str_cpy(b + str_len(b), " MS", 4);
    cv_text_in(12, 18, 106, &AF_M, b, T_TEXT, T_BG);
    fmt_int(b, (int32_t)(cut->end * 1000u / rate));
    str_cpy(b + str_len(b), " MS", 4);
    cv_text_in(122, 18, 106, &AF_M, b, T_TEXT, T_BG);
    if (srec.pad_mode && !srec.pad_pending) {
        cv_text_in(0, 36, 240, &AF_S, sample_record_pad_fitted() ? "SEL: FULL WAVE" : "SEL: FIT TRIM", T_TEXT, T_BG);
        cv_text_in(0, 50, 240, &AF_S, srec.confirm == 2u ? "NOT SAVED! HOME AGAIN: LEAVE IT" :
            sample_record_pad_can_save() ? "SAVE: KEEP START TO END" :
            sr_preview.remaining ? "PLAY: STOP PREVIEW" : sample_record_drive() ? "REC: FILES / EDIT: BACK" : "REC: REPLACE PAD / EDIT: BACK", srec.confirm ? T_ACCENT : T_MID, T_BG);
    } else {
        if (!srec.pad_pending)
            cv_text_in(0, 36, 240, &AF_S, sample_record_drive() ? "SAVE: KEEP   HOME: EXIT" :
                       "SAVE: KEEP   REC: AGAIN   HOME: EXIT", T_TEXT, T_BG);
        cv_text_in(0, 50, 240, &AF_S, srec.confirm == 2u ? "NOT SAVED! HOME AGAIN: LEAVE IT" : srec.pad_pending ? "WRITE FAILED / SAVE: RETRY" :
            srec.confirm == SR_SAVED ? "SAVED! K1: SLOT FOR ANOTHER CUT" :
            srec.confirm ? "SAVE AGAIN: REPLACE BANK" :
            sr_preview.remaining ? "PLAY: STOP PREVIEW" :
            srec.clipped ? "FILE CUT TO FIT / REC: FILES" :
            srec.slices ? "WHITE KEY: PLAY PAD / EDIT: ALL" : sample_record_drive() ? "REC: FILES / K2: 16 PADS" :
            "PLAY: PREVIEW / K2: 16 PADS", srec.confirm ? T_ACCENT : T_MID, T_BG);
    }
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
        fmt_int(b, (int32_t)i + 1);
        cv_text_in(x, y, 27, &AF_S, b, srec.pad == i ? T_BG : T_TEXT, bg);
        if (filled)
            cv_rect(x + 3, y + 13, 21, 1, srec.pad == i ? T_BG : T_THEME);
    }
    cv_text_in(0, 40, 240, &AF_S, ready ? "WHITE KEY: SELECT / REC: START-STOP" :
               "WHITE KEY: SELECT / HOME: EXIT", T_TEXT, T_BG);
    cv_text_in(0, 57, 240, &AF_S, "K1 BANK  K2 RATE  K3 MODE  K4 NORM", T_TEXT, T_BG);
    cv_blit(0, 168);
}

static void sample_record_draw(void)
{
    static struct {
        uint32_t last, meter, ms;
        int32_t mic_detail;
        sr_range_t cut;
        uint8_t state, slot, confirm, preview, usb, mic, selected, slices, quality, overview, normalize;
        uint8_t pad_mode, pad, pad_dirty, pad_pending, clear, clear_hint, files;
    } shown;
    if (sr_clear) {
        if (shown.clear != sr_clear || !sr_screen_open) {
            char title[] = "CLEAR USR1?";
            title[9] = (char)('1' + srec.slot);
            cv_begin(240, 90, T_BG);
            cv_text_in(0, 22, 240, &AF_M, title, T_ACCENT, T_BG);
            cv_text_in(0, 49, 240, &AF_S, sr_clear == SR_CLEAR_FAILED ? "FLASH ERASE FAILED" :
                       "DELETES ALL SAMPLES IN THIS BANK", T_TEXT, T_BG);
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
    int full = !sr_screen_open || trim != (shown.state == SR_TAKE) || shown.pad_mode != srec.pad_mode ||
               shown.files != sample_record_files();
    char b[32];
    if (full || shown.slot != srec.slot || shown.normalize != srec.normalize ||
        (trim && (shown.selected != srec.selected || shown.slices != srec.slices || shown.pad != srec.pad)))
        sample_record_header(trim);
    if (trim) {
        const sr_range_t *cut = &sr_ranges[srec.selected];
        int wave = full || sr_wave.n != srec.n || shown.selected != srec.selected || shown.overview != sr_wave.overview ||
                   shown.normalize != srec.normalize ||
                   shown.cut.start != cut->start || shown.cut.end != cut->end;
        if (wave)
            sample_record_trim_wave(cut);
        if (wave || shown.quality != srec.quality || shown.slices != srec.slices ||
            shown.confirm != srec.confirm || shown.preview != playing || shown.pad_dirty != srec.pad_dirty ||
            shown.pad_pending != srec.pad_pending)
            sample_record_trim_labels(cut, rate);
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
            shown.quality != srec.quality || shown.slices != srec.slices || shown.slot != srec.slot || shown.pad != srec.pad) {
            const char *status = !ready ? "USB INPUT OFF" : usb ? "READY TO SAMPLE" : "NO SOUND ON USB YET";
            if (mic)
                status = sample_record_status_name(mic);
            if (state == SR_RECORD)
                status = usb ? "RECORDING" : "WAITING FOR USB";
            else if (state == SR_ERROR)
                status = srec.fault == 2u ? "THIS BANK IS EMPTY" : srec.fault == 3u ? "BANK CANNOT BE TRIMMED" :
                         srec.fault ? "USB ERROR: TRY AGAIN" : "SAVE FAILED: TRY AGAIN";
            else if (srec.pad_mode && !sample_record_pad_space())
                status = usr_nz[srec.slot] && !usr_pads[srec.slot] ? "CLEAR BANK FOR PAD TAKES" : "PAD BANK FULL";
            cv_begin(240, 59, T_BG);
            cv_text_in(0, 5, 240, &AF_M, status, T_ACCENT, T_BG);
            fmt_int(b, (int32_t)rate);
            str_cpy(b + str_len(b), srec.pad_mode ? " HZ / PAD TAKES" : srec.slices ? " HZ / 16 SLICES" : " HZ / WHOLE", 16);
            cv_text_in(0, 36, 240, &AF_M, b, T_TEXT, T_BG);
            cv_blit(0, 65);
        }
        if (full || shown.state != state || shown.quality != srec.quality ||
            shown.clear_hint != clear_hint || fm1_ms - shown.last >= 100u) {
            uint32_t meter = srec.meter, w = meter * 220u / 32768u;
            uint32_t space = srec.pad_mode && state != SR_RECORD ? sample_record_pad_space() : SR_MAX_SAMPLES;
            uint32_t ms = (state == SR_RECORD ? srec.n : space) * 1000u / rate;
            if (full || shown.state != state || shown.ms != ms || shown.meter != w || shown.clear_hint != clear_hint) {
                cv_begin(240, 44, T_BG);
                fmt_int(b, (int32_t)ms);
                str_cpy(b + str_len(b), state == SR_RECORD ? " MS" : " MS MAX", 8);
                cv_text_in(0, clear_hint ? 0 : 5, 240, &AF_M, b, T_TEXT, T_BG);
                if (clear_hint) {
                    cv_rect(10, 17, 220, 15, T_SURF);
                    cv_text_in(10, CAP_IN(S, 15) + 17, 220, &AF_S, "CLEAR BANK: HOLD OCT-, TAP OCT+", T_TEXT, T_SURF);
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
        if (srec.pad_mode) {
            if (full || shown.pad != srec.pad || shown.slot != srec.slot || shown.mic != mic)
                sample_record_pad_grid(ready);
        } else if (full || shown.mic != mic || shown.mic_detail != mic_detail) {
            cv_begin(240, 72, T_BG);
            cv_text_in(0, 5, 240, &AF_S, "K1 BANK  K2 RATE  K3 MODE  K4 NORM", T_TEXT, T_BG);
            const char *hint = ready ? "REC: START / STOP   EDIT: LOAD BANK" :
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
    shown.slot = srec.slot;
    shown.quality = srec.quality;
    shown.slices = srec.slices;
    shown.selected = srec.selected;
    shown.confirm = srec.confirm;
    shown.preview = (uint8_t)playing;
    shown.overview = sr_wave.overview;
    shown.normalize = srec.normalize;
    shown.pad_mode = srec.pad_mode;
    shown.pad = srec.pad;
    shown.pad_dirty = srec.pad_dirty;
    shown.pad_pending = srec.pad_pending;
    shown.clear_hint = clear_hint;
    shown.files = (uint8_t)sample_record_files();
    sr_screen_open = 1;
    ui.force = 0;
}
#endif
