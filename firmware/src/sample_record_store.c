/* SPDX-License-Identifier: GPL-3.0-only */
/* Hybrid: only the selected SAMPLE bank, FSMP header published last. */
#if FELUCCA_SAMPLER
static void sample_record_took(void)                   /* a sound is loaded: a take as it was saved */
{
    srec.peak_known = srec.dirty = srec.fault = srec.fresh = srec.confirm = srec.clipped = srec.selected = srec.chop = 0;
    srec.normalize = srec.pad_gain != 0;
    srec.state = SR_TAKE;
}

/* a slot with one sound (a TONAL one, or an upload at one of the recorder's rates), or a take cut in 16 (before 0.9.6: a
 * BOARD of 16 pieces) */
static int sample_record_load(void)
{
    const smp_user_hdr_t *h = (const smp_user_hdr_t *)smp_user_xip(srec.slot);
    uint32_t n, start, end;
    int edited = (h->rsv & ~1u) == SMP_TRIM_META;
    if (!usr_nz[srec.slot] || !h->data_len || (h->nz != 1u && (!edited || h->nz != 16u)) ||
        (!edited && h->zone[0].looped) || !sample_record_rate_find(h->zone[0].rate))
        return -1;
    n = edited ? h->data_len * 2u - (h->rsv & 1u) : h->zone[0].n;
    start = edited ? h->rsv2[0] & SMP_TRIM_MASK : 0u;
    end = edited ? h->rsv2[1] : n;
    uint32_t gain = smp_saved_normalize(h);
    if (gain)
        end &= SMP_TRIM_MASK;
    if (start >= end || end > n || (n + 1u) / 2u != h->data_len)
        return -1;
    for (uint32_t i = 0; i < h->nz; i++)
        if (h->zone[i].ls < start || h->zone[i].n > end || h->zone[i].off ||
            (edited && h->zone[i].looped != SMP_TRIM_ZONE))
            return -1;
    memcpy(SR_DATA, (const uint8_t *)h + SMP_USER_DATA, h->data_len);
    if (st_crc32(SR_DATA, h->data_len) != h->crc)
        return -1;
    memcpy(srec.name, h->name, 8);                /* (a file's name stays with it) */
    srec.n = n;
    srec.seed[0] = srec.seed[1] = 0;
    srec.pad_gain = (uint16_t)gain;
    srec.root16 = h->nz == 1u ? h->zone[0].root16 : 60 * 16;
    srec.reversed = edited && (h->rsv2[0] & SMP_REV_TAG) != 0u;
    srec.play = SMP_ONCE;
    srec.from = 0;
    sr_ranges[0] = (sr_range_t){start, end};
    sample_record_took();
    if (h->nz == 16u) {
        srec.type = SR_BOARD;
        srec.chop = 4;
        for (uint32_t i = 0; i < 16u; i++)
            sr_ranges[i + 1u] = (sr_range_t){h->zone[i].ls, h->zone[i].n};
    }
    return 0;
}

static int sample_record_erase_sectors(uint32_t base, uint32_t bytes)
{
    usr_nz[srec.slot] = 0;
    for (uint32_t i = 0; i < 16u; i++)
        usr_zone[srec.slot][i].n = 0;
    for (uint32_t off = 0; off < bytes; off += 4096u) {
        int rc = st_erase(base + off);
        fm1_wdt_feed();
        if (rc)
            return rc;
    }
    return 0;
}

static int sample_record_clear_bank(void)
{
    if (!flash_ok || !sample_modal || transport_busy() ||
        srec.slot >= SMP_USER_SLOTS || !SMP_USER_HAS(srec.slot))
        return -1;
    int rc = sample_record_erase_sectors(SMP_USER_BASE + srec.slot * SMP_USER_SIZE, SMP_USER_SIZE);
    smp_user_scan(srec.slot);
    return rc;
}

/* the track plays what it keeps: a DRUM kit on the DRUM engine (KIT USR1..3), the others on SAMPLE */
static void sample_record_kept(void)
{
    track_t *t = &trk[srec.track];
    uint32_t e = srec.type == SR_DRUM ? ENGI_DRUM : ENGI_SAMPLE;
    if (t->eng_req != e)
        set_engine_of(t, e);
    t->p[P_E0] = (int16_t)(e == ENGI_DRUM ? DK_USR1 + srec.slot : SMP_NSETS + srec.slot);
    if (e == ENGI_SAMPLE)
        t->p[P_E3] = 0;
    t->user = 0;
    autosave_soon();
}

static int sample_record_commit(const smp_user_hdr_t *header)
{
    uint8_t verify[256];
    uint32_t bytes = header->data_len, base, off;
    if (!flash_ok || !sample_modal || !bytes || bytes > SMP_USER_SIZE - SMP_USER_DATA ||
        srec.slot >= SMP_USER_SLOTS || !SMP_USER_HAS(srec.slot) || transport_busy())
        return -1;
    base = SMP_USER_BASE + srec.slot * SMP_USER_SIZE;
    if (base < SMP_USER_BASE || base + SMP_USER_SIZE > SMP_USER_BASE + SMP_USER_SLOTS * SMP_USER_SIZE)
        return -1;
    int rc = sample_record_erase_sectors(base, SMP_USER_SIZE);
    for (off = 0; off < bytes && !rc; off += sizeof verify) {
        uint32_t k = bytes - off < sizeof verify ? bytes - off : sizeof verify;
        rc = st_prog(base + SMP_USER_DATA + off, SR_DATA + off, k);
        if (!rc) rc = st_read(base + SMP_USER_DATA + off, verify, k);
        if (!rc && memcmp(verify, SR_DATA + off, k)) rc = -1;
        fm1_wdt_feed();
    }
    const uint8_t *meta = (const uint8_t *)header;
    if (!rc) rc = st_prog(base + 4u, meta + 4u, sizeof *header - 4u);
    for (off = 4u; off < sizeof *header && !rc; off += sizeof verify) {
        uint32_t k = sizeof *header - off < sizeof verify ? sizeof *header - off : sizeof verify;
        rc = st_read(base + off, verify, k);
        if (!rc && memcmp(verify, meta + off, k)) rc = -1;
    }
    if (!rc) rc = st_prog(base, &header->magic, 4u);
    smp_user_scan(srec.slot);
    if (rc || !usr_nz[srec.slot]) return -1;
    sample_record_kept();
    return 0;
}

/* a pad's sound made TONAL: its decoder starts at the state its cut had; coded again from 0/0 (turned round twice) */
static void sample_record_reseed(void)
{
    sample_record_reverse();
    sample_record_reverse();
}

/* a TONAL slot: the whole take stays in it and its one zone starts from the decoder's state at the cut, so that it can be
 * opened again and trimmed wider */
static int sample_record_save(void)
{
    smp_user_hdr_t header = {0};
    uint32_t n = srec.n, bytes = (n + 1u) / 2u, pos = 0;
    int32_t pc[2] = {0, 0};
    sr_range_t cut = sr_ranges[0];
    if (srec.state != SR_TAKE || srec.fault || !n || n > SR_MAX_SAMPLES || cut.start >= cut.end)
        return -1;
    header.magic = SMP_USER_MAGIC;
    header.version = 1;
    header.nz = 1;
    header.rsv = SMP_TRIM_META | (n & 1u);
    memcpy(header.name, srec.name[0] ? srec.name : "USB TAKE", 8);
    header.data_len = bytes;
    header.rsv2[0] = cut.start | (srec.reversed ? SMP_REV_TAG : 0u);
    header.rsv2[1] = cut.end;
    uint32_t gain = sample_record_norm_gain();
    if (gain)
        header.rsv2[1] |= SMP_NORM_TAG | (gain << SMP_TRIM_BITS);
    if (srec.seed[0] || srec.seed[1])                 /* (off a pad: such a slot decodes from 0) */
        sample_record_reseed();
    header.crc = st_crc32(SR_DATA, bytes);
    while (pos < cut.start) {
        adpcm_data_next(SR_DATA, &pos, pc);
        if (!(pos & 4095u))
            fm1_wdt_feed();
    }
    header.zone[0] = (smp_zone_t){0, cut.end, cut.start, cut.end - 1u, sample_record_rate(), srec.root16,
                                  pc[0], pc[1], 0, 127, SMP_TRIM_ZONE};
    return sample_record_commit(&header);
}

static const smp_pad_bank_t *sample_record_pad_bank(void)
{
    return (const smp_pad_bank_t *)smp_user_xip(srec.slot);
}

static uint32_t sample_record_note_pad(uint32_t note)   /* the pad of a zone's note (31: none) */
{
    for (uint32_t i = 0; i < 16u; i++)
        if (note == 53u + SMP_PAD_KEYS[i])
            return i;
    return 31u;
}

static uint32_t sample_record_pad_mask(void)
{
    uint32_t mask = 0;
    const smp_pad_bank_t *bank = sample_record_pad_bank();
    if (usr_pads[srec.slot] && usr_nz[srec.slot])
        for (uint32_t i = 0; i < bank->fsmp.nz; i++) {
            uint32_t key = (uint32_t)bank->fsmp.zone[i].lo - 53u;
            if (key < 27u)
                mask |= 1u << key;
        }
    return mask;
}

/* the most samples that fit beside the pads that stay (0: none) */
static uint32_t sample_record_pad_space(void)
{
    const smp_pad_bank_t *bank = sample_record_pad_bank();
    uint32_t bytes = SMP_USER_SIZE - SMP_USER_DATA, set = sample_record_targets();
    if (!usr_nz[srec.slot] || !usr_pads[srec.slot])        /* (a TONAL slot is replaced: SAVE asks) */
        return bytes * 2u;
    for (uint32_t i = 0; i < bank->fsmp.nz; i++) {
        const smp_zone_t *z = &bank->fsmp.zone[i];
        if (!((set >> sample_record_note_pad(z->lo)) & 1u)) {
            uint32_t n = (z->n + 1u) / 2u;
            if (n > bytes)
                return 0;
            bytes -= n;
        }
    }
    return bytes * 2u;
}

static int sample_record_pad_load(void)
{
    const smp_pad_bank_t *bank = sample_record_pad_bank();
    uint32_t note = 53u + SMP_PAD_KEYS[srec.pad];
    if (!usr_nz[srec.slot] || !usr_pads[srec.slot])
        return -1;
    for (uint32_t i = 0; i < bank->fsmp.nz; i++) {
        const smp_zone_t *z = &bank->fsmp.zone[i];
        if (z->lo != note)
            continue;
        if (!sample_record_rate_find(z->rate))
            return -1;
        memcpy(SR_DATA, (const uint8_t *)bank + SMP_USER_DATA + z->off, (z->n + 1u) / 2u);
        srec.n = z->n;
        /* Legacy takes start at 0/0, with the saved state at the cut instead. */
        srec.seed[0] = z->ls ? 0 : z->pred;
        srec.seed[1] = z->ls ? 0 : z->idx;
        srec.pad_gain = SMP_PAD_GAIN(usr_pad_word[srec.slot][i]);
        srec.play = (uint8_t)SMP_PAD_PLAY(usr_pad_word[srec.slot][i]);
        srec.reversed = (usr_pad_word[srec.slot][i] & SMP_PAD_REV) != 0u;
        srec.root16 = 60 * 16;
        srec.name[0] = 0;
        srec.from = (uint8_t)(srec.slot * 16u + srec.pad + 1u);
        sr_ranges[0] = (sr_range_t){z->ls, z->le + 1u};
        sample_record_took();
        return 0;
    }
    return -1;
}

/* bytes at .. at + k of a bank's new audio: the pads that stay, moved down to close the gaps, then the take's pieces (an
 * odd START: its codes a nibble on, not coded again). from[]: the old place of a pad that stays, or its piece's first
 * sample | SR_PIECE */
#define SR_PIECE 0x80000000u
static void sample_record_stream(const smp_user_hdr_t *h, const uint32_t *from, const uint8_t *old, uint32_t at, uint8_t *b,
                                 uint32_t k)
{
    for (uint32_t i = 0; i < h->nz; i++) {
        const smp_zone_t *z = &h->zone[i];
        uint32_t size = (z->n + 1u) / 2u, j = at > z->off ? at - z->off : 0u;
        for (; j < size && z->off + j < at + k; j++) {
            uint8_t *d = &b[z->off + j - at];
            uint32_t c = from[i] & ~SR_PIECE;
            if (!(from[i] & SR_PIECE)) {
                *d = old[c + j];
                continue;
            }
            c += 2u * j;                                    /* two codes, the second none past the end */
            *d = (uint8_t)((SR_DATA[c >> 1] >> (c & 1u) * 4u) & 15u);
            c++;
            if (2u * j + 1u < z->n)
                *d |= (uint8_t)(((SR_DATA[c >> 1] >> (c & 1u) * 4u) & 15u) << 4);
        }
    }
}

/* (Skipp 0.9.6) the take's pieces to their pads (none: only the bank's type), the other pads as they are; the take stays
 * in RAM for another cut. The bank is written a sector at a time, each made of what lies at its place or after it, so
 * nothing is read once it has been written over; the magic goes last. 0, or -1: nothing written, -2: the bank is lost */
static int sample_record_pads_save(uint32_t pieces)
{
    const smp_pad_bank_t *old = sample_record_pad_bank();
    const uint8_t *audio = (const uint8_t *)old + SMP_USER_DATA;
    uint8_t *sec = SR_SPARE;                               /* a sector, then the bank's new header */
    smp_pad_bank_t *bank = (smp_pad_bank_t *)(sec + 4096u);
    smp_user_hdr_t *h = &bank->fsmp;
    int16_t mix[3][16];
    uint32_t from[16], kept = usr_pads[srec.slot] ? usr_nz[srec.slot] : 0u, bytes = 0, crc = 0, at, i, j, mixed = 0;
    uint32_t base = SMP_USER_BASE + srec.slot * SMP_USER_SIZE, end, set = pieces ? sample_record_targets() : 0u;
    int rc = 0;
#if FELUCCA_USB_MIC
    sr_files_stale = 1;                                    /* (its list was there) */
#endif
    if (!flash_ok || !sample_modal || srec.slot >= SMP_USER_SLOTS || !SMP_USER_HAS(srec.slot) || transport_busy() ||
        srec.fault || (pieces ? srec.state != SR_TAKE : !kept))
        return -1;
    if (kept && st_crc32(audio, old->fsmp.data_len) != old->fsmp.crc)
        return -1;
    memset(bank, 0, sizeof *bank);
    h->magic = SMP_USER_MAGIC;
    h->version = 1;
    h->rsv = SMP_PADS_META;
    h->rsv2[0] = srec.type == SR_DRUM ? SMP_BANK_DRUM : 0u;
    memcpy(h->name, srec.type == SR_DRUM ? "USB KIT\0" : "USB PADS", 8);
    for (i = 0; i < kept; i++) {
        const smp_zone_t *z = &old->fsmp.zone[i];
        if ((set >> sample_record_note_pad(z->lo)) & 1u)
            continue;
        if (z->off < bytes)                                /* (ours lie in order, apart) */
            return -1;
        from[h->nz] = z->off;
        h->zone[h->nz] = *z;
        h->zone[h->nz].off = bytes;
        bank->gain[h->nz] = usr_pad_word[srec.slot][i];
        for (j = 0; j < 3u; j++) {
            mix[j][h->nz] = usr_mix[srec.slot][j][i];
            mixed |= mix[j][h->nz] != (j ? 0 : 127);
        }
        bytes += (z->n + 1u) / 2u;
        h->nz++;
    }
    for (i = 0; i < pieces; i++) {
        const sr_range_t *cut = sample_record_piece(i);
        uint32_t n = cut->end - cut->start, note = 53u + SMP_PAD_KEYS[sample_record_piece_pad(i)], pos = 0;
        int32_t pcm[2] = {srec.seed[0], srec.seed[1]};
        if (cut->start >= cut->end || cut->end > srec.n || h->nz >= 16u ||
            (n + 1u) / 2u > SMP_USER_SIZE - SMP_USER_DATA - bytes)
            return -1;
        while (pos < cut->start) {
            adpcm_data_next(SR_DATA, &pos, pcm);
            if (!(pos & 4095u))
                fm1_wdt_feed();
        }
        from[h->nz] = SR_PIECE | cut->start;
        h->zone[h->nz] = (smp_zone_t){bytes, n, 0, n - 1u, sample_record_rate(), note * 16, pcm[0], pcm[1], note, note,
                                      SMP_TRIM_ZONE};
        bank->gain[h->nz] = (uint16_t)(sample_record_norm_gain() | srec.play << 14 | (srec.reversed ? SMP_PAD_REV : 0u));
        for (j = 0; j < 3u; j++)
            mix[j][h->nz] = j ? 0 : 127;
        bytes += (n + 1u) / 2u;
        h->nz++;
    }
    h->data_len = bytes;
    for (at = 0; at < bytes; at += j) {
        j = bytes - at < 4096u ? bytes - at : 4096u;
        sample_record_stream(h, from, audio, at, sec, j);
        crc = st_crc32_on(crc, sec, j);
        fm1_wdt_feed();
    }
    h->crc = crc;
    usr_nz[srec.slot] = 0;
    for (i = 0; i < 16u; i++)
        usr_zone[srec.slot][i].n = 0;
    end = SMP_USER_DATA + bytes;
    for (at = 0; at < end && !rc; at += 4096u) {
        uint32_t head = at ? 0u : SMP_USER_DATA, k = end - at < 4096u ? end - at : 4096u;
        sample_record_stream(h, from, audio, at + head - SMP_USER_DATA, sec + head, k - head);
        if (head) {
            memcpy(sec, bank, SMP_USER_DATA);
            memset(sec, 0xFF, 4);
        }
        for (i = 0, rc = -1; i < 3u && rc; i++) {
            uint8_t verify[256];
            rc = st_erase(base + at);
            if (!rc) rc = st_prog(base + at, sec, k);
            for (j = 0; j < k && !rc; j += sizeof verify) {
                uint32_t m = k - j < sizeof verify ? k - j : sizeof verify;
                rc = st_read(base + at + j, verify, m);
                if (!rc && memcmp(verify, sec + j, m)) rc = -1;
            }
            fm1_wdt_feed();
        }
    }
    if (!rc) rc = st_prog(base, &h->magic, 4u);
    smp_user_scan(srec.slot);
    if (rc || !usr_nz[srec.slot])
        return -2;
    if (mixed) {                                           /* the SAMPLES page's LEVEL and sends go on with their pads */
        for (j = 0; j < 3u; j++)
            memcpy(usr_mix[srec.slot][j], mix[j], h->nz * sizeof mix[0][0]);
        smx_save |= (uint8_t)(1u << srec.slot);
    }
    sample_record_kept();
    return 0;
}
#endif
