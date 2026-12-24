/* SPDX-License-Identifier: GPL-3.0-only */
/* Skipp: the folders and WAV files on a USB drive, read into the recorder's buffer. Read only: FAT16 and FAT32, with an
 * MBR, a GPT or no partition table, 512-byte sectors, long names. Below it: usb_drive_gen() and usb_drive_read()
 * (usb_drive_host.c; tests/drive_file_test.c brings its own). Main loop, and only while the recorder has the delay's
 * memory: the list and the sector buffers live there, past the bank and the monitor FIFO. */
#define DF_NAME 40u
#define DF_MAX 800u                                     /* rows a folder shows */
#define DF_BLOCK 8u                                     /* sectors a read of file data */
typedef struct { uint32_t cluster, size; char name[DF_NAME]; } df_row_t;   /* size DF_DIR: a folder */
#define DF_DIR 0xffffffffu
typedef struct {
    df_row_t row[DF_MAX];
    uint8_t fat[512], sec[512], data[DF_BLOCK * 512u];
} df_mem_t;
#define DF ((df_mem_t *)(void *)(dly_buf + SMP_USER_SIZE / sizeof dly_buf[0] + 2u * SR_MONITOR_FRAMES))
_Static_assert(sizeof dly_buf >= SMP_USER_SIZE + 2u * SR_MONITOR_FRAMES * sizeof dly_buf[0] + sizeof(df_mem_t),
               "delay RAM holds one FSMP bank, the monitor FIFO and a drive's list");
enum { DF_OK, DF_E_READ, DF_E_EXFAT, DF_E_FORMAT, DF_E_WAV, DF_E_KIND, DF_E_EMPTY, DF_E_STOP };
static struct {
    uint32_t gen;                                       /* the drive the list is from, 0 none */
    uint32_t fat_lba, root_lba, data_lba, root, clusters, fat_at;
    uint32_t dir;                                       /* the folder shown: its first cluster, 0 the root */
    uint16_t n, cur, root_sectors;
    uint8_t spc, wide, err, more;                       /* wide: FAT32 */
} df;

static uint32_t df_u16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t df_u32(const uint8_t *p) { return df_u16(p) | df_u16(p + 2) << 16; }

static int df_read(uint32_t lba, uint8_t *b, uint32_t n) { return usb_drive_read(lba, b, n) ? DF_E_READ : DF_OK; }

/* a volume at lba: DF_OK mounted, or why not */
static int df_volume(uint32_t lba)
{
    const uint8_t *b = DF->sec;
    uint32_t reserved, fats, fat_size, total, used, spc;
    if (df_read(lba, DF->sec, 1))
        return DF_E_READ;
    if (!memcmp(b + 3, "EXFAT   ", 8))
        return DF_E_EXFAT;
    spc = b[13];
    reserved = df_u16(b + 14);
    fats = b[16];
    if (b[510] != 0x55u || b[511] != 0xaau || (b[0] != 0xebu && b[0] != 0xe9u) || df_u16(b + 11) != 512u || !spc ||
        (spc & (spc - 1u)) || !reserved || !fats || fats > 2u)
        return DF_E_FORMAT;
    fat_size = df_u16(b + 22) ? df_u16(b + 22) : df_u32(b + 36);
    total = df_u16(b + 19) ? df_u16(b + 19) : df_u32(b + 32);
    df.root_sectors = (uint16_t)((df_u16(b + 17) * 32u + 511u) / 512u);
    if (!fat_size || fat_size > total / fats)
        return DF_E_FORMAT;
    used = reserved + fats * fat_size + df.root_sectors;
    if (used >= total)
        return DF_E_FORMAT;
    df.clusters = (total - used) / spc;
    df.wide = !df_u16(b + 22);
    if ((!df.wide && (df.clusters < 4085u || df.clusters >= 65525u)) || df.clusters > 0x0ffffff0u ||   /* (FAT12: floppies) */
        fat_size < (df.clusters + 2u) / (df.wide ? 128u : 256u))
        return DF_E_FORMAT;
    df.root = df.wide ? df_u32(b + 44) : 0u;
    df.spc = (uint8_t)spc;
    df.fat_lba = lba + reserved;
    df.root_lba = lba + reserved + fats * fat_size;
    df.data_lba = lba + used;
    df.fat_at = 0;                                      /* (sector 0 is never a FAT's) */
    return DF_OK;
}

static int df_mount(void)
{
    uint32_t part[4], i, n = 0;
    int r = df_volume(0), found;
    const uint8_t *b = DF->sec;
    if (r != DF_E_FORMAT || b[510] != 0x55u || b[511] != 0xaau)
        return r;
    if (b[450] == 0xeeu) {                              /* GPT: the first four entries, but not the EFI partition */
        if (df_read(1, DF->sec, 1))
            return DF_E_READ;
        if (memcmp(b, "EFI PART", 8) || df_u32(b + 84) != 128u || df_u32(b + 76))
            return DF_E_FORMAT;
        if (df_read(df_u32(b + 72), DF->sec, 1))
            return DF_E_READ;
        for (i = 0; i < 4u; i++)
            if (df_u32(b + 128u * i) && df_u32(b + 128u * i) != 0xc12a7328u && !df_u32(b + 128u * i + 36u))
                part[n++] = df_u32(b + 128u * i + 32u);
    } else {
        for (i = 0; i < 4u; i++)
            if (b[450u + 16u * i] && df_u32(b + 454u + 16u * i))
                part[n++] = df_u32(b + 454u + 16u * i);
    }
    for (i = 0; i < n; i++) {
        found = df_volume(part[i]);
        if (found == DF_OK || found == DF_E_READ)
            return found;
        if (found == DF_E_EXFAT)
            r = found;
    }
    return r;
}

/* the cluster after c: 0 the chain's end, or broken (*err set) */
static uint32_t df_next(uint32_t c, int *err)
{
    uint32_t per = df.wide ? 128u : 256u, lba = df.fat_lba + c / per, v;
    if (lba != df.fat_at) {
        df.fat_at = 0;
        if ((*err = df_read(lba, DF->fat, 1)))
            return 0;
        df.fat_at = lba;
    }
    v = df.wide ? df_u32(DF->fat + 4u * (c % per)) & 0x0fffffffu : df_u16(DF->fat + 2u * (c % per));
    if (v >= (df.wide ? 0x0ffffff8u : 0xfff8u))
        return 0;
    if (v < 2u || v >= df.clusters + 2u) {
        *err = DF_E_READ;
        return 0;
    }
    return v;
}

static uint32_t df_up(uint32_t c) { return c >= 'a' && c <= 'z' ? c - 32u : c; }

static int df_after(const df_row_t *a, const df_row_t *b)   /* a's place is after b's: folders first, then by name */
{
    uint32_t i, x, y;
    if ((a->size == DF_DIR) != (b->size == DF_DIR))
        return b->size == DF_DIR;
    for (i = 0; i < DF_NAME; i++) {
        x = df_up((uint8_t)a->name[i]);
        y = df_up((uint8_t)b->name[i]);
        if (x != y)
            return x > y;
        if (!x)
            break;
    }
    return 0;
}

/* One 32-byte entry. A long name's pieces come before it, last first; ln holds the piece number expected next. */
static void df_entry(const uint8_t *e, char *name, uint32_t *ln)
{
    static const uint8_t at[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
    uint32_t i, j, seq = e[0] & 0x3fu;
    df_row_t *row;
    if ((e[11] & 0x3fu) == 0x0fu) {
        if (e[0] == 0xe5u) {
            *ln = 0;
            return;
        }
        if (e[0] & 0x40u) {
            memset(name, 0, DF_NAME);
            *ln = seq;
        } else if (*ln != seq + 1u || !seq) {
            *ln = 0;
            return;
        } else
            *ln = seq;
        for (i = 0; i < 13u; i++) {
            uint32_t c = df_u16(e + at[i]), p = (seq - 1u) * 13u + i;
            if (!c || c == 0xffffu)
                break;
            if (p < DF_NAME - 1u)
                name[p] = c >= 32u && c < 127u ? (char)c : '_';
        }
        return;
    }
    i = *ln == 1u;                                      /* a whole long name came before */
    *ln = 0;
    if (e[0] == 0xe5u || (e[11] & 0x0eu) || e[0] == '.')   /* erased; hidden, system or a label; "." and ".." */
        return;
    if (!(e[11] & 0x10u) && memcmp(e + 8, "WAV", 3))    /* (a .wav's short name ends in WAV, a long one's alias too) */
        return;
    if (!i) {
        memset(name, 0, DF_NAME);
        for (i = 0, j = 0; i < 11u; i++) {
            if (i == 8u && e[8] != ' ')
                name[j++] = '.';
            if (e[i] != ' ')
                name[j++] = e[i] >= 32u && e[i] < 127u ? (char)e[i] : '_';
        }
    }
    if (name[0] == '.')                                 /* "._KICK.WAV": a Mac's notes on a file */
        return;
    if (df.n == DF_MAX) {
        df.more = 1;
        return;
    }
    row = &DF->row[df.n];
    row->cluster = df_u16(e + 26) | (df.wide ? df_u16(e + 20) << 16 : 0u);
    row->size = e[11] & 0x10u ? DF_DIR : df_u32(e + 28);
    if (row->size != DF_DIR && row->size > 0x7fffffffu)
        return;
    memcpy(row->name, name, DF_NAME);
    df.n++;
}

/* the folder at cluster dir (0: the root) into the list; the cursor on the folder come from, if it is there */
static int df_list(uint32_t dir, uint32_t from)
{
    char name[DF_NAME];
    uint32_t c = dir ? dir : df.root, i, j, gap, left, s, ln = 0, first = 0, parent = 0;
    int err = DF_OK;
    df.n = df.cur = 0;
    df.more = 0;
    df.dir = dir;
    if (dir) {
        str_cpy(DF->row[0].name, "..", DF_NAME);
        DF->row[0].size = DF_DIR;
        DF->row[0].cluster = 0;
        df.n = first = 1;
    }
    for (left = 4096; left; left--) {                   /* (a folder's clusters at most: a chain in a ring ends) */
        uint32_t lba = c ? df.data_lba + (c - 2u) * df.spc : df.root_lba, sectors = c ? df.spc : df.root_sectors;
        if (c && (c < 2u || c >= df.clusters + 2u))
            return DF_E_READ;
        for (s = 0; s < sectors; s++) {
            if (df_read(lba + s, DF->sec, 1))
                return DF_E_READ;
            for (i = 0; i < 512u; i += 32u) {
                const uint8_t *e = DF->sec + i;
                if (!e[0])
                    goto sort;
                if (e[0] == '.' && e[1] == '.')
                    parent = df_u16(e + 26) | (df.wide ? df_u16(e + 20) << 16 : 0u);
                df_entry(e, name, &ln);
            }
            fm1_wdt_feed();
        }
        if (!c || !(c = df_next(c, &err)))
            break;
    }
    if (err)
        return err;
sort:
    if (dir)
        DF->row[0].cluster = parent == df.root ? 0u : parent;
    for (gap = (df.n - first) / 2u; gap; gap /= 2u) {
        for (i = first + gap; i < df.n; i++) {
            df_row_t t = DF->row[i];
            for (j = i; j >= first + gap && df_after(&DF->row[j - gap], &t); j -= gap)
                DF->row[j] = DF->row[j - gap];
            DF->row[j] = t;
        }
        fm1_wdt_feed();
    }
    for (i = first; from && i < df.n; i++)
        if (DF->row[i].size == DF_DIR && DF->row[i].cluster == from)
            df.cur = (uint16_t)i;
    return DF_OK;
}

/* ---- a file, read forward */
typedef struct { uint32_t cluster, sector, at, have, left; int err; } df_file_t;

static uint32_t df_fill(df_file_t *f)                   /* more of it into DF->data: the bytes, 0 the end or an error */
{
    uint32_t n;
    if (!f->left || f->err)
        return 0;
    if (f->sector == df.spc) {
        f->sector = 0;
        f->cluster = df_next(f->cluster, &f->err);
        if (!f->cluster && !f->err)
            f->err = DF_E_READ;                         /* the chain is shorter than the size says */
    }
    if (f->err)
        return 0;
    n = df.spc - f->sector < DF_BLOCK ? df.spc - f->sector : DF_BLOCK;
    if (f->cluster < 2u || f->cluster >= df.clusters + 2u ||
        df_read(df.data_lba + (f->cluster - 2u) * df.spc + f->sector, DF->data, n)) {
        f->err = DF_E_READ;
        return 0;
    }
    f->sector += n;
    n *= 512u;
    if (n > f->left)
        n = f->left;
    f->left -= n;
    f->at = 0;
    f->have = n;
    fm1_wdt_feed();
    return n;
}

static uint32_t df_get(df_file_t *f, uint8_t *b, uint32_t n)   /* n bytes to b (0: skipped): as many as there were */
{
    uint32_t got = 0, k;
    while (got < n) {
        if (f->at == f->have && !df_fill(f))
            break;
        k = f->have - f->at < n - got ? f->have - f->at : n - got;
        if (b)
            memcpy(b + got, DF->data + f->at, k);
        f->at += k;
        got += k;
    }
    return got;
}

typedef struct { uint32_t rate, channels, bytes, real, frames; } df_wav_t;

static int df_wav_head(df_file_t *f, df_wav_t *w)       /* leaves the file at its first frame */
{
    uint8_t h[40];
    uint32_t n, tag, k;
    w->rate = 0;
    if (df_get(f, h, 12) != 12u || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        return f->err ? f->err : DF_E_WAV;
    while (df_get(f, h, 8) == 8u) {
        n = df_u32(h + 4);
        if (!memcmp(h, "data", 4)) {
            uint32_t rest = f->left + f->have - f->at;
            if (!w->rate)
                return DF_E_WAV;
            if (!n || n > rest)                         /* (a recorder that never wrote the length) */
                n = rest;
            w->frames = n / (w->channels * w->bytes);
            return w->frames ? DF_OK : DF_E_EMPTY;
        }
        if (n > 0x7fffffffu)
            return DF_E_WAV;
        k = 0;
        if (!memcmp(h, "fmt ", 4)) {
            k = n < sizeof h ? n : sizeof h;
            if (k < 16u || df_get(f, h, k) != k)
                return f->err ? f->err : DF_E_WAV;
            tag = df_u16(h);
            if (tag == 0xfffeu && k >= 26u)
                tag = df_u16(h + 24);
            w->channels = df_u16(h + 2);
            w->rate = df_u32(h + 4);
            w->bytes = df_u16(h + 14) / 8u;
            w->real = tag == 3u;
            if ((tag != 1u && tag != 3u) || !w->channels || w->channels > 8u || w->rate < 4000u || w->rate > 192000u ||
                (df_u16(h + 14) & 7u) || !w->bytes || w->bytes > 4u || (w->real && w->bytes != 4u) ||
                df_u16(h + 12) != w->channels * w->bytes)
                return DF_E_KIND;
        }
        n += n & 1u;
        if (df_get(f, 0, n - k) != n - k)
            break;
    }
    return f->err ? f->err : DF_E_WAV;
}

static int32_t df_sample(const uint8_t *p, const df_wav_t *w)   /* one channel as 16 bits */
{
    if (w->real) {                                      /* IEEE single, 1.0 = full scale, without the soft-float code */
        uint32_t v = df_u32(p), e = v >> 23 & 255u, m = (v & 0x7fffffu) | 0x800000u;
        int32_t x = e < 111u ? 0 : e >= 127u ? 32767 : (int32_t)(m >> (135u - e));
        return v >> 31 ? -x : x;
    }
    return w->bytes == 1u ? ((int32_t)p[0] - 128) * 256 : (int16_t)df_u16(p + w->bytes - 2u);
}

/* The file at row i into the recorder's buffer, mono, at the recorder's rate: K2's. Each output sample is the mean of the
 * input it covers (above the output rate), or on the line between two (below it). As much as the bank has room for; more
 * of the file than that sets srec.clipped. tick: called now and then with the done part of 256; not 0 stops it. */
static int df_load(uint32_t i, int (*tick)(uint32_t))
{
    const df_row_t *row = &DF->row[i];
    df_file_t f = {row->cluster, 0, 0, 0, row->size, 0};
    df_wav_t w;
    uint32_t in, out = SR_RATE[srec.quality], a, b, need, done, next = 0, stride, j;
    int32_t sum = 0, prev = 0, x;
    uint8_t frame[32];
    int r = df_wav_head(&f, &w);
    if (r)
        return r;
    in = w.rate;
    for (a = in, b = out; b;) {                         /* in and out over their common divisor */
        uint32_t t = a % b;
        a = b;
        b = t;
    }
    in /= a;
    out /= a;
    while (in > 65535u) {                               /* (sums below stay in 32 bits; the pitch moves by < 0.01 %) */
        in = (in + 1u) / 2u;
        out = (out + 1u) / 2u;
    }
    stride = w.channels * w.bytes;
    sample_record_start();
    need = in;
    for (done = 0; done < w.frames && srec.state == SR_RECORD; done++) {
        if (df_get(&f, frame, stride) != stride)
            break;
        x = df_sample(frame, &w);
        if (w.channels > 1u)
            x = (x + df_sample(frame + w.bytes, &w)) / 2;
        if (in >= out) {
            if (need > out) {
                sum += x * (int32_t)out;
                need -= out;
            } else {
                sum += x * (int32_t)need;
                sample_record_encode(sum / (int32_t)in);
                sum = x * (int32_t)(out - need);
                need = in - (out - need);
            }
        } else {                                        /* next: the next output's place after prev, of out */
            if (!done)
                prev = x;
            else
                for (; next < out && srec.state == SR_RECORD; next += in)
                    sample_record_encode(prev + (x - prev) * (int32_t)next / (int32_t)out);
            if (done)
                next -= out;
            prev = x;
        }
        if (!(done & 4095u)) {
            j = srec.n / (srec.limit / 256u + 1u);
            a = done / (w.frames / 256u + 1u);
            if (tick && tick(a > j ? a : j)) {
                srec.n = 0;
                sample_record_stop();
                return DF_E_STOP;
            }
        }
    }
    if (f.err)
        srec.fault = 1;
    srec.clipped = srec.state != SR_RECORD && done < w.frames;
    sample_record_stop();
    if (f.err || srec.state != SR_TAKE) {
        srec.fault = 0;
        srec.state = SR_IDLE;
        return f.err ? f.err : DF_E_EMPTY;
    }
    /* the slot's name: the file's, eight characters in capitals without .WAV (BREAK and FUNK stand in for SLICE's) */
    memset(srec.name, 0, sizeof srec.name);
    for (i = 0; i < sizeof srec.name && row->name[i] && !(row->name[i] == '.' && df_up((uint8_t)row->name[i + 1u]) == 'W' &&
         df_up((uint8_t)row->name[i + 2u]) == 'A' && df_up((uint8_t)row->name[i + 3u]) == 'V' && !row->name[i + 4u]); i++)
        srec.name[i] = (char)df_up((uint8_t)row->name[i]);
    return DF_OK;
}
