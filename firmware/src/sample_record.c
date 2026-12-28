/* SPDX-License-Identifier: GPL-3.0-only */
/* Hybrid: USB capture into the ordinary SAMPLE banks. The paused mixer lends
 * its delay line. No flash is touched until the user presses SAVE. */
#if FELUCCA_SAMPLER
enum { SR_OFF, SR_IDLE, SR_RECORD, SR_TAKE, SR_ERROR };
#define SR_MAX_SAMPLES ((SMP_USER_SIZE - SMP_USER_DATA) * 2u)
#define SR_DATA ((uint8_t *)dly_buf + SMP_USER_DATA)
#define SR_NORM_PEAK 23170u                        /* -3 dBFS */
static uint8_t sample_norm_pref = 1;
static const uint8_t SR_DECIMATION[] = {2, 4, 6};
static const uint16_t SR_RATE[] = {22050, 11025, 7350};
typedef struct { uint32_t start, end; } sr_range_t; /* end is exclusive */
_Static_assert(sizeof dly_buf >= SMP_USER_SIZE, "delay RAM holds one FSMP bank");
_Static_assert(SR_MAX_SAMPLES <= SMP_TRIM_MASK, "FSMP trim end fits beside the gain");
/* (Skipp 0.9.6) what a slot is: TONAL, one sound the keys play in tune; DRUM, a hit a pad for the DRUM engine's lanes;
 * BOARD, a sound a key, each at its own pitch and length */
enum { SR_TONAL, SR_DRUM, SR_BOARD, SR_TYPES };
#define SR_SPEED_MIN (-24)
#define SR_SPEED_MAX 12
static struct {
    volatile uint32_t n, meter;
    uint32_t limit;
    volatile uint8_t state, usb_on, fault;
    uint8_t slot, track, confirm, pair, index, releasing, quality, selected;
    uint8_t type;                               /* SR_TONAL .. */
    uint8_t chop;                               /* the take in 1 << chop pieces, a key each (0: whole) */
    uint8_t play, reversed;                     /* SMP_ONCE ..; turned round (sample_record_reverse) */
    int8_t speed;                               /* semitones (the sound's rate: nothing is resampled) */
    uint8_t normalize, peak_known, pad, dirty;
    uint8_t from;                               /* the pad this take was loaded from: slot * 16 + pad + 1 (0: none) */
    int16_t root16;                             /* a TONAL slot's root key (a recording: C4) */
    uint16_t peak, pad_gain;
    int32_t seed[2];                            /* decoder state before the first stored sample */
    int32_t predictor, sum;
    char name[8];                               /* the drive file it came from, no name: a recording */
    uint8_t clipped;                            /* the file was longer than the room for it */
    uint8_t fresh;                              /* (Skipp) a recording not saved yet: HOME asks (confirm 2) */
} srec;
/* Entire take, then its pieces (CHOP). The recorder has no audio-sized RAM allocation of its own. */
static sr_range_t sr_ranges[17] __attribute__((section(".ramx")));
static struct {
    volatile uint32_t remaining;                  /* output frames; published after the decoder state */
    uint32_t pos, end, inc, frac;                 /* inc: samples a frame, Q16 (never over 1) */
    int32_t pcm[2], was;
    uint16_t norm_q8;
    uint8_t fade_in;
} sr_preview __attribute__((section(".ramx")));
#define SR_MONITOR_FRAMES 512u
/* PCM lives past the FSMP bank in the paused mixer's delay line. */
#define SR_MONITOR_PCM (dly_buf + SMP_USER_SIZE / sizeof dly_buf[0])
_Static_assert(sizeof dly_buf >= SMP_USER_SIZE + 2u * SR_MONITOR_FRAMES * sizeof dly_buf[0],
               "delay RAM holds one FSMP bank and the monitor FIFO");
static volatile uint32_t sr_monitor_read, sr_monitor_write;
static uint8_t sr_monitor_primed;
static int sample_record_save(void);          /* sample_record_store.c, after storage */
static int sample_record_load(void);
static int sample_record_pad_load(void);
static int sample_record_pads_save(uint32_t pieces);
static int sample_record_clear_bank(void);
static uint32_t sample_record_pad_space(void);
static uint32_t sample_record_pad_mask(void);

static int sample_record_pads(void) { return srec.type != SR_TONAL; }
static uint32_t sample_record_pieces(void) { return 1u << srec.chop; }
static sr_range_t *sample_record_piece(uint32_t i) { return &sr_ranges[srec.chop ? i + 1u : 0u]; }
/* the pad piece i goes to: from the picked one on, as far as they fit */
static uint32_t sample_record_piece_pad(uint32_t i)
{
    uint32_t n = sample_record_pieces();
    return (srec.pad + n > 16u ? 16u - n : srec.pad) + i;
}

/* the pads the take's pieces go to, a bit each */
static uint32_t sample_record_targets(void)
{
    return (sample_record_pieces() == 16u ? 0xFFFFu : (1u << sample_record_pieces()) - 1u) << sample_record_piece_pad(0);
}

/* a sound as it was loaded, its pad the picked one: nothing to keep */
static int sample_record_unchanged(void)
{
    return srec.from == srec.slot * 16u + srec.pad + 1u && !srec.dirty && !sr_ranges[0].start && sr_ranges[0].end == srec.n;
}

/* the stored rate (smp_zone_t.rate) at RATE q, SPEED s; the take's */
static uint32_t sample_record_rate_of(uint32_t q, int32_t s)
{
    return s ? (65536u / SR_DECIMATION[q] * (pow2_q16(s * 16) >> 2)) >> 14 : 65536u / SR_DECIMATION[q];
}
static uint32_t sample_record_rate(void) { return sample_record_rate_of(srec.quality, srec.speed); }
/* .. back to RATE and SPEED, the least SPEED that gives it; 0: not one of ours */
static int sample_record_rate_find(uint32_t rate)
{
    for (int32_t d = 0; d <= -SR_SPEED_MIN; d++)
        for (int32_t s = -d; s <= d; s += d ? 2 * d : 1)
            for (uint32_t q = 0; q < NELEM(SR_DECIMATION); q++)
                if (s <= SR_SPEED_MAX && rate == sample_record_rate_of(q, s)) {
                    srec.quality = (uint8_t)q;
                    srec.speed = (int8_t)s;
                    return 1;
                }
    return 0;
}

static uint32_t sample_record_norm_gain(void)
{
    if (!srec.normalize)
        return 0;
    if (srec.pad_gain)
        return srec.pad_gain;
    if (!srec.peak_known) {
        uint32_t pos = 0, peak = 0;
        sr_range_t cut = sample_record_pads() ? sr_ranges[0] : (sr_range_t){0, srec.n};
        int32_t pcm[2] = {srec.seed[0], srec.seed[1]};
        while (pos < cut.end) {
            adpcm_data_next(SR_DATA, &pos, pcm);
            uint32_t level = (uint32_t)(pcm[0] < 0 ? -pcm[0] : pcm[0]);
            if (pos > cut.start && level > peak)
                peak = level;
            if (!(pos & 4095u))
                fm1_wdt_feed();
        }
        srec.peak = (uint16_t)peak;
        srec.peak_known = 1;
    }
    return srec.peak ? (uint32_t)clamp((int32_t)((SR_NORM_PEAK << 8) / srec.peak), 1, SMP_NORM_MAX) : 256u;
}

static void sample_monitor_reset(void)
{
    sr_monitor_read = sr_monitor_write;
    sr_monitor_primed = 0;
}

/* The USB interrupt publishes complete stereo frames. The DAC owns the read position. */
static void sample_monitor_push(const int16_t *pcm, uint32_t n)
{
    uint32_t w = sr_monitor_write, space = SR_MONITOR_FRAMES - (w - sr_monitor_read);
    if (n > space)
        n = space;
    for (uint32_t i = 0; i < n; i++, w++) {
        uint32_t j = 2u * (w & (SR_MONITOR_FRAMES - 1u));
        SR_MONITOR_PCM[j] = pcm[2u * i];
        SR_MONITOR_PCM[j + 1u] = pcm[2u * i + 1u];
    }
    RING_PUBLISH();
    sr_monitor_write = w;
}

/* USB and I2S have independent clocks. Adjust consumption by a frame per half when the FIFO drifts. */
static __attribute__((noinline)) void sample_monitor_render(int32_t *out, int32_t gain)
{
    uint32_t r = sr_monitor_read, available = sr_monitor_write - r;
    if (!srec.usb_on || available < HALF_FRAMES + 2u || (!sr_monitor_primed && available < 2u * HALF_FRAMES)) {
        memset(out, 0, HALF_FRAMES * 2u * sizeof *out);
        if (!srec.usb_on)
            sample_monitor_reset();
        sr_monitor_primed = 0;
        return;
    }
    sr_monitor_primed = 1;
    uint32_t consume = available > 3u * HALF_FRAMES ? HALF_FRAMES + 1u :
                       available < 2u * HALF_FRAMES ? HALF_FRAMES - 1u : HALF_FRAMES;
    uint32_t step = (consume << 12) / HALF_FRAMES;
    for (uint32_t i = 0, phase = 0; i < HALF_FRAMES; i++, phase += step) {
        uint32_t p = 2u * ((r + (phase >> 12)) & (SR_MONITOR_FRAMES - 1u));
        uint32_t q = (p + 2u) & (2u * SR_MONITOR_FRAMES - 1u);
        int32_t frac = (int32_t)(phase & 4095u);
        for (uint32_t c = 0; c < 2u; c++) {
            int32_t a = SR_MONITOR_PCM[p + c], b = SR_MONITOR_PCM[q + c];
            int32_t sample = a + (((b - a) * frac) >> 12);
            out[2u * i + c] = (sample * gain) >> 12;
        }
    }
    RING_PUBLISH();
    sr_monitor_read = r + consume;
}

static void sample_preview_start(const sr_range_t *cut)
{
    uint32_t pos = 0;
    int32_t pcm[2] = {srec.seed[0], srec.seed[1]};
    if (cut->start >= cut->end || cut->end > srec.n)
        return;
    /* Seek in the main loop. The audio interrupt only decodes the samples it plays. */
    while (pos <= cut->start) {
        adpcm_data_next(SR_DATA, &pos, pcm);
        if (!(pos & 4095u)) fm1_wdt_feed();
    }
    sr_preview.pos = pos;
    sr_preview.end = cut->end;
    sr_preview.pcm[0] = pcm[0];
    sr_preview.pcm[1] = pcm[1];
    sr_preview.was = pcm[0];
    sr_preview.inc = sample_record_rate();
    sr_preview.frac = sr_preview.fade_in = 0;
    sr_preview.norm_q8 = (uint16_t)sample_record_norm_gain();
    RING_PUBLISH();
    sr_preview.remaining = (uint32_t)(((uint64_t)(cut->end - cut->start) << 16) / sr_preview.inc);
}

/* Mono audition of the staged stream, at its recorded rate, with short fades at the cut.
 * The ordinary mixer cannot run while SR_DATA borrows its delay buffer. */
static void sample_preview_render(int32_t *out, uint32_t n, int32_t gain)
{
    uint32_t left = sr_preview.remaining, count = left < n ? left : n;
    for (uint32_t i = 0; i < count; i++, left--) {
        int32_t fade = left - 1u < sr_preview.fade_in ? (int32_t)left - 1 : sr_preview.fade_in;
        int32_t x = sr_preview.was + (((sr_preview.pcm[0] - sr_preview.was) * (int32_t)(sr_preview.frac >> 2)) >> 14);
        x = (smp_normalize(x, sr_preview.norm_q8) * fade) >> 5;
        out[2u * i] = out[2u * i + 1u] = (x * gain) >> 12;
        sr_preview.frac += sr_preview.inc;
        if (sr_preview.frac >= 65536u) {
            sr_preview.frac -= 65536u;
            sr_preview.was = sr_preview.pcm[0];
            if (sr_preview.pos < sr_preview.end)
                adpcm_data_next(SR_DATA, &sr_preview.pos, sr_preview.pcm);
        }
        if (sr_preview.fade_in < 32u)
            sr_preview.fade_in++;
    }
    if (count < n)
        memset(out + 2u * count, 0, (n - count) * 2u * sizeof *out);
    sr_preview.remaining = left;
}

/* CHOP: START .. END in equal pieces, each from a whole byte of the first on */
static void sample_record_split(void)
{
    uint32_t start = sr_ranges[0].start, length = sr_ranges[0].end - start, n = sample_record_pieces();
    srec.selected = 0;
    for (uint32_t i = 0; i < n && srec.chop; i++) {
        sr_ranges[i + 1u].start = start + (length * i / n & ~1u);
        sr_ranges[i + 1u].end = start + (i + 1u < n ? length * (i + 1u) / n & ~1u : length);
    }
}

static void sample_record_stop(void)
{
    if (srec.state == SR_RECORD) {
        sr_ranges[0] = (sr_range_t){0, srec.n};
        srec.fresh = srec.n && !srec.fault;
        RING_PUBLISH();
        srec.state = srec.fault ? SR_ERROR : srec.n ? SR_TAKE : SR_IDLE;
    }
}

static void sample_record_usb(uint32_t on)
{
    srec.usb_on = on != 0u;
    if (!on)
        sample_record_stop();
}

static void sample_record_bad_packet(void)
{
    if (srec.state == SR_RECORD) {
        srec.fault = 1;
        sample_record_stop();
    }
}

static void sample_record_start(void)
{
    srec.n = srec.meter = 0;
    srec.selected = srec.chop = srec.play = srec.reversed = srec.from = srec.dirty = 0;
    srec.speed = 0;
    srec.root16 = 60 * 16;
    srec.fault = srec.confirm = srec.pair = srec.index = 0;
    srec.peak = 0;
    srec.pad_gain = 0;
    srec.seed[0] = srec.seed[1] = 0;
    srec.peak_known = 1;
    srec.name[0] = 0;
    srec.clipped = srec.fresh = 0;
    srec.normalize = sample_norm_pref;
    srec.predictor = srec.sum = 0;
    RING_PUBLISH();
    srec.state = SR_RECORD;
}

/* one sample as an IMA ADPCM code (eng_sample.c and tools/sampleio.py's format); *pred, *index the encoder's state */
static inline uint32_t sample_record_code(int32_t pcm, int32_t *pred, int32_t *index)
{
    uint32_t code = 0;
    int32_t diff = pcm - *pred, step = IMA_STEP[*index], delta = step >> 3;
    if (diff < 0) { code = 8; diff = -diff; }
    if (diff >= step) { code |= 4; diff -= step; delta += step; }
    if (diff >= (step >> 1)) { code |= 2; diff -= step >> 1; delta += step >> 1; }
    if (diff >= (step >> 2)) { code |= 1; delta += step >> 2; }
    *pred = clamp(*pred + (code & 8u ? -delta : delta), -32768, 32767);
    *index = clamp(*index + IMA_IDX[code & 7u], 0, 88);
    return code;
}

/* One mono sample, low nibble first, initial state 0/0. Called only by the USB owner. */
static void sample_record_encode(int32_t pcm)
{
    uint32_t n = srec.n, code;
    int32_t index = srec.index;
    code = sample_record_code(pcm, &srec.predictor, &index);
    srec.index = (uint8_t)index;
    uint32_t level = (uint32_t)(srec.predictor < 0 ? -srec.predictor : srec.predictor);
    if (level > srec.peak)
        srec.peak = (uint16_t)level;
    if (n & 1u)
        SR_DATA[n >> 1] |= (uint8_t)(code << 4);
    else
        SR_DATA[n >> 1] = (uint8_t)code;
    srec.n = n + 1u;
    if (srec.n == srec.limit)
        sample_record_stop();
}

/* Stereo PCM frames from either USB input. This consumes the USB clock directly, without
 * the DAC's clock drift or a playback resampler. Pair state crosses packets. */
static __attribute__((noinline)) void sample_record_pcm(const int16_t *pcm, uint32_t frames)
{
    uint32_t i;
    if (!sample_modal || srec.state == SR_TAKE)
        return;
    sample_monitor_push(pcm, frames);
    if (srec.state != SR_RECORD) {
        for (i = 0; i < frames; i++) {
            int32_t mono = ((int32_t)pcm[2u * i] + pcm[2u * i + 1u]) / 2;
            uint32_t level = (uint32_t)(mono < 0 ? -mono : mono);
            if (level > srec.meter)
                srec.meter = level;
        }
        return;
    }
    for (i = 0; i < frames && srec.state == SR_RECORD; i++) {
        int32_t mono = ((int32_t)pcm[2u * i] + pcm[2u * i + 1u]) / 2;
        uint32_t level = (uint32_t)(mono < 0 ? -mono : mono);
        if (level > srec.meter)
            srec.meter = level;
        srec.sum += mono;
        if (++srec.pair == SR_DECIMATION[srec.quality]) {
            sample_record_encode(srec.sum / SR_DECIMATION[srec.quality]);
            srec.sum = 0;
            srec.pair = 0;
        }
    }
}

/* (Skipp 0.9.6) the paused delay line past the monitor FIFO (and a drive's file list: ui_sample_record.c reads it again) */
#define SR_SPARE ((uint8_t *)dly_buf + SMP_USER_SIZE + 2u * SR_MONITOR_FRAMES * sizeof dly_buf[0])
#define SR_REV_BLOCK 1024u
typedef struct {
    int16_t pred[SR_MAX_SAMPLES / SR_REV_BLOCK + 1u], pcm[SR_REV_BLOCK];
    uint8_t idx[SR_MAX_SAMPLES / SR_REV_BLOCK + 1u], half[(SR_MAX_SAMPLES / 2u + 1u) / 2u];
} sr_rev_t;
_Static_assert(sizeof dly_buf >= SMP_USER_SIZE + 2u * SR_MONITOR_FRAMES * sizeof dly_buf[0] + sizeof(sr_rev_t),
               "delay RAM holds a take and the half of it that REVERSE needs");
/* REVERSE: the take coded again from its end to its start. A block at a time from the last (the decoder's state at each
 * is kept by a first pass); the first half of the result waits beside the take, the second goes where the blocks read by
 * then were. Not while it is recorded or heard */
static void sample_record_reverse(void)
{
    sr_rev_t *r = (sr_rev_t *)SR_SPARE;
    uint32_t n = srec.n, half = (n / 2u + 1u) / 2u, pos = 0, at = 0, b, i;
    int32_t pcm[2] = {srec.seed[0], srec.seed[1]}, pred = 0, index = 0;
    if (srec.state != SR_TAKE || !n)
        return;
    sr_preview.remaining = 0;
    while (pos < n) {
        if (!(pos % SR_REV_BLOCK)) {
            r->pred[pos / SR_REV_BLOCK] = (int16_t)pcm[0];
            r->idx[pos / SR_REV_BLOCK] = (uint8_t)pcm[1];
            fm1_wdt_feed();
        }
        adpcm_data_next(SR_DATA, &pos, pcm);
    }
    for (b = (n - 1u) / SR_REV_BLOCK + 1u; b--; ) {
        pos = b * SR_REV_BLOCK;
        pcm[0] = r->pred[b];
        pcm[1] = r->idx[b];
        for (i = 0; i < SR_REV_BLOCK && pos < n - at; i++) {
            adpcm_data_next(SR_DATA, &pos, pcm);
            r->pcm[i] = (int16_t)pcm[0];
        }
        while (i--) {
            uint8_t *d = at / 2u < half ? &r->half[at / 2u] : &SR_DATA[at / 2u];
            uint32_t code = sample_record_code(r->pcm[i], &pred, &index);
            *d = (uint8_t)(at & 1u ? *d | code << 4 : code);
            at++;
        }
        fm1_wdt_feed();
    }
    memcpy(SR_DATA, r->half, half);
    for (i = 0; i <= (srec.chop ? sample_record_pieces() : 0u); i++)
        sr_ranges[i] = (sr_range_t){n - sr_ranges[i].end, n - sr_ranges[i].start};   /* (a piece stays on its key) */
    srec.seed[0] = srec.seed[1] = 0;
    srec.reversed ^= 1u;
    srec.dirty = 1;
    srec.peak_known = 0;
    srec.pad_gain = 0;
}
#endif
