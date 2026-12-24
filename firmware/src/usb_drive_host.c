/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Copyright (C) 2026 Adrien Tibi (Recursive Field Instruments)
 * Copyright (C) 2026 the fm1-base authors
 * Bulk-only transport adapted from Felucca BSP chip/usb_host.c (rev c29b169), the SCSI commands from fm1-base
 * device/usbdisk.c. See LICENSING.md.
 * Skipp changes: read only, one block of commands at a time from the main loop, every packet through uh_rx / ep1tx. */
/* The main loop owns the controller for a whole drive session (uh.run stays 0, so TIMER5 leaves it alone). Nothing here
 * writes to the drive: TEST UNIT READY, REQUEST SENSE, READ CAPACITY(10) and READ(10) are the only commands. */
enum { UD_ERR = -1, UD_STALL = -2, UD_GONE = -3 };
#define UD_WAIT_MS 2000u                                /* a packet's deadline: a sleeping drive takes a while */
#define UD_MAX_ERRORS 16u

static void uh_drive_start(void)
{
    uh.drive = 1;
    sie_wr(S_FADDR, uh.dev);
    sie_wr(S_INDEX, UH_STREAM_EP);
    fm1_usb_ep_rxbuf(UH_STREAM_EP, uh_rx);
    sie_wr(S_RXMAXP, 0xffu);                            /* AC79 DMA maximum, as in device mode */
    sie_wr(S_RXCSR1, 0x90u);                            /* flush and clear toggle */
    sie_wr(S_RXCSR2, 0);
    sie_wr(S_RXTYPE, 0x20u | uh.disk.in);               /* bulk */
    sie_wr(S_RXINTERVAL, 0);                            /* no NAK limit: an IN request waits for the drive */
    fm1_usb_ep_txbuf(UH_STREAM_EP, ep1tx);
    sie_wr(S_TXMAXP, 0xffu);
    sie_wr(S_TXCSR1, 0x48u);
    sie_wr(S_TXCSR2, 0x20u);                            /* the TX half of a bidirectional endpoint */
    sie_wr(S_TXTYPE, 0x20u | uh.disk.out);
    sie_wr(S_TXINTERVAL, 0);
    fm1_usb_ep_enable(1u << UH_STREAM_EP);
    uh.status = USB_MIC_STARTING;
    uh.t_ms = uh.start_ms = fm1_ms;
}

static int ud_gone(void)
{
    if (uh.drive) {
        uh.drive = 0;
        uh.status = USB_MIC_LOST;                       /* usb_mic_task starts the port over */
    }
    return UD_GONE;
}

/* n bytes out, 64 a packet; each waited for until the drive has taken it */
static int ud_out(const uint8_t *b, uint32_t n)
{
    if (!uh.drive)
        return UD_GONE;
    sie_wr(S_FADDR, uh.dev);
    sie_wr(S_INDEX, UH_STREAM_EP);
    while (n) {
        uint32_t k = n > 64u ? 64u : n, t = fm1_ms, errors = 0;
        memcpy(ep1tx, b, k);
        fm1_usb_ep_send(UH_STREAM_EP, ep1tx, k);
        sie_wr(S_TXCSR1, 0x01u);                        /* TxPktRdy */
        for (;;) {
            uint32_t csr = sie_rd(S_TXCSR1);
            if (csr & 0x20u) {                          /* the endpoint halted */
                sie_wr(S_TXCSR1, 0);
                return UD_STALL;
            }
            if (csr & 0x84u) {                          /* error or NAK timeout: the same packet again */
                if ((csr & 4u) && ++errors >= UD_MAX_ERRORS)
                    return ud_gone();
                sie_wr(S_TXCSR1, 0x01u);
            } else if (!(csr & 3u))
                break;                                  /* taken */
            if (fm1_ms - t > UD_WAIT_MS)
                return ud_gone();
            fm1_wdt_feed();
        }
        b += k;
        n -= k;
    }
    return 0;
}

/* up to n bytes in; a short packet ends it. The bytes received, or < 0 */
static int ud_in(uint8_t *b, uint32_t n)
{
    uint32_t got = 0;
    if (!uh.drive)
        return UD_GONE;
    sie_wr(S_FADDR, uh.dev);
    sie_wr(S_INDEX, UH_STREAM_EP);
    while (got < n) {
        uint32_t t = fm1_ms, errors = 0, csr, count;
        fm1_usb_ep_rxbuf(UH_STREAM_EP, uh_rx);
        sie_wr(S_RXCSR1, 0x20u);                        /* ReqPkt */
        while (!((csr = sie_rd(S_RXCSR1)) & 1u)) {
            if (csr & 0x40u) {
                sie_wr(S_RXCSR1, 0);
                return UD_STALL;
            }
            if (csr & 0x0cu) {                          /* asked again, the toggle kept */
                if (++errors >= UD_MAX_ERRORS)
                    return ud_gone();
                sie_wr(S_RXCSR1, 0x20u);
            }
            if (fm1_ms - t > UD_WAIT_MS) {
                sie_wr(S_RXCSR1, 0);
                return ud_gone();
            }
            fm1_wdt_feed();
        }
        count = sie_rd(S_RXCOUNT1) | sie_rd(S_RXCOUNT2) << 8;
        if (count > 64u)
            count = 64u;
        fm1_usb_rx_sync();
        memcpy(b + got, uh_rx, count < n - got ? count : n - got);
        sie_wr(S_RXCSR1, 0x10u);                        /* the packet released */
        got += count < n - got ? count : n - got;
        if (count < 64u)
            break;
    }
    return (int)got;
}

/* CLEAR_FEATURE(ENDPOINT_HALT), and that endpoint's toggle started over */
static int ud_clear(uint32_t in)
{
    int r;
    if (!uh.drive)
        return UD_GONE;
    r = uh_ctl(uh.dev, 0x02, 1, 0, (uint16_t)(in ? 0x80u | uh.disk.in : uh.disk.out), 0, 0, uh.mps0);
    sie_wr(S_FADDR, uh.dev);
    sie_wr(S_INDEX, UH_STREAM_EP);
    sie_wr(in ? S_RXCSR1 : S_TXCSR1, in ? 0x90u : 0x48u);
    return r < 0 ? ud_gone() : 0;
}

/* bulk-only transport's reset recovery (BOT 1.0, 5.3.4) */
static int ud_reset(void)
{
    if (!uh.drive)
        return UD_GONE;
    if (uh_ctl(uh.dev, 0x21, 0xff, 0, uh.disk.iface, 0, 0, uh.mps0) < 0)
        return ud_gone();
    return ud_clear(1) || ud_clear(0) ? UD_GONE : UD_ERR;
}

static int ud_csw(void)
{
    uint8_t s[13];
    uint32_t tag;
    int r = ud_in(s, sizeof s);
    if (r == UD_STALL) {                                /* a halted IN before the status: cleared, asked again */
        if ((r = ud_clear(1)) < 0)
            return r;
        r = ud_in(s, sizeof s);
    }
    if (r == UD_GONE)
        return r;
    if (r == (int)sizeof s) {
        memcpy(&tag, s + 4, 4);
        if (!memcmp(s, "USBS", 4) && tag == uh.tag && s[12] <= 1u)
            return s[12];
    }
    return ud_reset();                                  /* out of step */
}

/* one command with an IN data phase of len bytes (or none): 0 passed, 1 the drive refused it, < 0 the transport */
static int ud_cmd(const uint8_t *cb, uint32_t cblen, uint8_t *data, uint32_t len)
{
    uint8_t w[31] = {'U', 'S', 'B', 'C'};
    int r, got = 0;
    uh.tag++;
    memcpy(w + 4, &uh.tag, 4);
    memcpy(w + 8, &len, 4);
    w[12] = 0x80u;
    w[14] = (uint8_t)cblen;
    memcpy(w + 15, cb, cblen);
    r = ud_out(w, sizeof w);
    if (r == UD_STALL)
        return ud_reset();
    if (r < 0)
        return r;
    if (len) {
        got = ud_in(data, len);
        if (got == UD_STALL)                            /* the drive gave less: the halt cleared, then its status */
            got = ud_clear(1);
        if (got < 0)
            return got;
    }
    r = ud_csw();
    return !r && (uint32_t)got != len ? 1 : r;
}

/* sense key << 8 | additional code; clears the condition */
static uint32_t ud_sense(void)
{
    static const uint8_t rs[6] = {3, 0, 0, 0, 18, 0};
    uint8_t d[18];
    return ud_cmd(rs, sizeof rs, d, sizeof d) ? 0u : (uint32_t)(d[2] & 15u) << 8 | d[12];
}

static uint32_t ud_be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* Main loop, while a drive is on the port: brings it to READY without holding the panel up, then asks after it every
 * second, so a card pulled from its reader or a stick pulled from a hub is noticed with nobody reading. */
static void usb_drive_task(uint32_t now)
{
    static const uint8_t tur[6] = {0}, rc[10] = {0x25};
    uint8_t cap[8];
    uint32_t ready = uh.status == USB_DRIVE_READY;
    int r;
    if (fm1_usb_line())
        uh.line_idle = 0;
    else if (now - uh.line_ms >= 20u) {
        uh.line_ms = now;
        if (++uh.line_idle >= 5u) {
            ud_gone();
            return;
        }
    }
    if (now - uh.t_ms < (ready ? 1000u : 100u))
        return;
    r = ud_cmd(tur, sizeof tur, 0, 0);
    uh.t_ms = fm1_ms;
    if (r == UD_GONE || (!r && ready))
        return;
    if (r) {
        uint32_t sense = r == 1 ? ud_sense() : 0u;
        if (!uh.drive)
            return;
        if (ready) {
            uh.status = USB_MIC_STARTING;               /* another card, or none: read again from the start */
            uh.start_ms = fm1_ms;
        }
        if (sense == 0x23au)
            uh.status = USB_DRIVE_NO_MEDIA;
        else if (fm1_ms - uh.start_ms > 5000u)
            uh.status = USB_DRIVE_ERROR;
        return;
    }
    r = ud_cmd(rc, sizeof rc, cap, sizeof cap);
    if (r) {
        if (r == 1)
            ud_sense();
        if (uh.drive)
            uh.status = USB_DRIVE_ERROR;
        return;
    }
    if (ud_be32(cap + 4) != 512u || ud_be32(cap) == 0xffffffffu) {
        uh.status = USB_DRIVE_SECTORS;                  /* 4 KB sectors, or past 2 TB */
        return;
    }
    uh.sectors = ud_be32(cap) + 1u;
    uh.disk_gen++;
    if (!uh.disk_gen)
        uh.disk_gen = 1;
    uh.status = USB_DRIVE_READY;
}

/* 0: no drive to read. Another number: another drive, or the same one plugged in again */
static uint32_t usb_drive_gen(void)
{
    return uh.drive && uh.status == USB_DRIVE_READY ? uh.disk_gen : 0u;
}

static int usb_drive_read(uint32_t lba, uint8_t *b, uint32_t n)
{
    uint8_t cb[10] = {0x28, 0, (uint8_t)(lba >> 24), (uint8_t)(lba >> 16), (uint8_t)(lba >> 8), (uint8_t)lba, 0,
                      (uint8_t)(n >> 8), (uint8_t)n, 0};
    if (!usb_drive_gen() || lba >= uh.sectors || n > uh.sectors - lba)
        return -1;
    for (uint32_t tries = 0; tries < 2u; tries++) {
        int r = ud_cmd(cb, sizeof cb, b, n * 512u);
        if (r != 0 && r != UD_GONE)
            ud_sense();
        uh.t_ms = fm1_ms;
        if (!r)
            return 0;
        if (!uh.drive)
            break;
    }
    return -1;
}
