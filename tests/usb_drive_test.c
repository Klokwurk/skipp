/* SPDX-License-Identifier: GPL-3.0-only */
/* Skipp: a USB drive on the FM-1's port, straight or behind a hub, on the firmware's own host code (usb_mic_host.c,
 * usb_drive_host.c). The controller's registers and the devices are models: a hub, a stick that answers bulk-only
 * transport from a made-up disk, and a microphone. They follow the USB, hub-class and bulk-only specifications, not a
 * measured FM-1.   tests/usb_drive_test */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#define FELUCCA_SAMPLER 1
#define FELUCCA_UAC 1
#define FELUCCA_OTA 0
#define FELUCCA_CDC 0
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
static void sample_record_usb(uint32_t on) { (void)on; }
static void sample_record_bad_packet(void) {}
static void sample_record_pcm(const int16_t *p, uint32_t n) { (void)p; (void)n; }
static void fm1_delay_ms(uint32_t ms) { (void)ms; }
#include "../firmware/src/usb.c"
static uint32_t sample_modal;
static void fm1_wdt_feed(void);

/* ------------------------------------------------------------ the devices --- */
enum { HUB = 1, STICK, MIC };
typedef struct {
    int kind, plugged, addr, config, next_addr;
    int halt_in, halt_out, tog_in, tog_out;
} dev_t;
static dev_t hub = {HUB}, stick = {STICK}, mic = {MIC};
static dev_t *root, *port_dev[5];                       /* what is on the FM-1's port, and on the hub's 1..4 */
static int port_changed[5], port_reset_done[5], port_on[5];
static struct {
    int media, not_ready, fail_reads, stall_reads, bad_tag, silent, errors, naks, blocks4k, attention;
    uint32_t reads, writes, stalls, resets;
} m = {.media = 1};
#define DISK 100000u
static uint8_t cbw[31], reply[70000];
static uint32_t reply_n, reply_at, stage, status, tag;  /* stage 0 a CBW, 1 data in, 2 the CSW */
static uint32_t sense;

static const uint8_t stick_dev[18] = {18, 1, 0, 2, 0, 0, 0, 64, 1, 2, 3, 4, 0, 1, 1, 2, 3, 1};
static const uint8_t hub_dev[18] = {18, 1, 0, 2, 9, 0, 0, 64, 1, 2, 3, 4, 0, 1, 1, 2, 3, 1};
static const uint8_t stick_cfg[32] = {9, 2, 32, 0, 1, 1, 0, 0x80, 100, 9, 4, 0, 0, 2, 8, 6, 0x50, 0,
                                      7, 5, 0x82, 2, 64, 0, 0, 7, 5, 0x03, 2, 64, 0, 0};
static const uint8_t mic_cfg[18] = {9, 2, 18, 0, 1, 1, 0, 0x80, 50, 9, 4, 0, 0, 0, 1, 1, 0, 0};
static const uint8_t hub_cfg[25] = {9, 2, 25, 0, 1, 1, 0, 0xe0, 50, 9, 4, 0, 0, 1, 9, 0, 0, 0, 7, 5, 0x81, 3, 1, 0, 12};
static const uint8_t hub_desc[9] = {9, 0x29, 4, 0, 0, 50, 100, 0, 0xff};

static void disk(uint32_t lba, uint8_t *b) { for (uint32_t i = 0; i < 512u; i++) b[i] = (uint8_t)(lba * 7u + i + (i >> 8)); }

static dev_t *at(int addr)
{
    if (root && root->plugged && root->addr == addr)
        return root;
    if (root == &hub && hub.plugged && hub.config)
        for (int p = 1; p <= 4; p++)
            if (port_dev[p] && port_dev[p]->plugged && port_on[p] == 2 && port_dev[p]->addr == addr)
                return port_dev[p];
    return 0;
}

static int control(dev_t *d, const uint8_t *s, uint8_t *b)   /* the IN data's length, -1 a stall */
{
    uint32_t val = s[2] | s[3] << 8, idx = s[4] | s[5] << 8, len = s[6] | s[7] << 8, n = 0;
    const uint8_t *p = 0;
    if (s[0] == 0x80 && s[1] == 6 && s[3] == 1) p = d->kind == HUB ? hub_dev : stick_dev, n = 18;
    else if (s[0] == 0x80 && s[1] == 6 && s[3] == 2)
        p = d->kind == HUB ? hub_cfg : d->kind == MIC ? mic_cfg : stick_cfg,
        n = d->kind == HUB ? sizeof hub_cfg : d->kind == MIC ? sizeof mic_cfg : sizeof stick_cfg;
    else if (s[0] == 0 && s[1] == 5) d->next_addr = (int)val;     /* (from the status stage on) */
    else if (s[0] == 0 && s[1] == 9) d->config = (int)val, d->tog_in = d->tog_out = 0;
    else if (d->kind == HUB && s[0] == 0xa0) p = hub_desc, n = 9;
    else if (d->kind == HUB && s[0] == 0x23) {
        if (idx < 1 || idx > 4) return -1;
        if (s[1] == 3 && val == 8 && !port_on[idx]) port_on[idx] = 1;
        else if (s[1] == 3 && val == 4) {
            port_on[idx] = 2; port_reset_done[idx] = 1;
            if (port_dev[idx]) port_dev[idx]->addr = 0, port_dev[idx]->config = 0;
        } else if (s[1] == 1 && val == 16) port_changed[idx] = 0;
        else if (s[1] == 1 && val == 20) port_reset_done[idx] = 0;
    } else if (d->kind == HUB && s[0] == 0xa3) {
        int there = port_dev[idx] && port_dev[idx]->plugged && port_on[idx];
        static uint8_t st[4];
        st[0] = (uint8_t)(there | (there && port_on[idx] == 2 ? 2 : 0));
        st[1] = 1;
        st[2] = (uint8_t)(port_changed[idx] | port_reset_done[idx] << 4);
        st[3] = 0;
        p = st, n = 4;
    } else if (d->kind == STICK && s[0] == 0x02 && s[1] == 1) {
        assert(d->config && val == 0 && (idx == 0x82 || idx == 0x03));
        m.stalls++;
        if (idx == 0x82) d->halt_in = d->tog_in = 0;
        else d->halt_out = d->tog_out = 0;
    } else if (d->kind == STICK && s[0] == 0x21 && s[1] == 0xff) stage = 0, m.resets++;
    else return -1;
    if (n > len) n = len;
    if (n) memcpy(b, p, n);
    return (int)n;
}

static void command(void)                               /* a CBW came */
{
    const uint8_t *c = cbw + 15;
    uint32_t want, lba = (uint32_t)c[2] << 24 | c[3] << 16 | c[4] << 8 | c[5], n = c[7] << 8 | c[8], i;
    assert(!memcmp(cbw, "USBC", 4) && !cbw[13]);
    memcpy(&tag, cbw + 4, 4);
    memcpy(&want, cbw + 8, 4);
    reply_n = reply_at = 0;
    status = 0;
    if (c[0] == 3) {
        memset(reply, 0, 18);
        reply[2] = (uint8_t)(sense >> 8), reply[12] = (uint8_t)sense;
        reply_n = 18, sense = 0;
    } else if (!m.media) status = 1, sense = 0x23a;
    else if (m.attention) status = 1, sense = 0x628, m.attention = 0;
    else if (m.not_ready > 0) status = 1, sense = 0x204, m.not_ready--;
    else if (c[0] == 0) ;
    else if (c[0] == 0x25) {
        memset(reply, 0, 8);
        uint32_t last = DISK - 1u;
        for (i = 0; i < 4; i++) reply[i] = (uint8_t)(last >> (24 - 8 * i));
        reply[6] = m.blocks4k ? 16 : 2;
        reply_n = 8;
    } else if (c[0] == 0x28) {
        m.reads++;
        assert(lba + n <= DISK && want == n * 512u);
        for (i = 0; i < n; i++) disk(lba + i, reply + 512u * i);
        reply_n = n * 512u;
        if (m.fail_reads) m.fail_reads--, status = 1, sense = 0x311, reply_n = 0;
        if (m.stall_reads) m.stall_reads--, status = 1, sense = 0x311, reply_n = 512u;
    } else { m.writes++; status = 1; }
    assert(want >= reply_n);
    stage = want ? 1 : 2;
    if (stage == 1 && reply_n < want && !(reply_n % 64u) && !reply_n) stick.halt_in = 1, stage = 2;
}

/* ------------------------------------------------------------ the controller --- */
static uint32_t faddr, idx_, csr0, rxcsr, txcsr, count0, rxcount, devctl_, rxtype, txtype, rxmax, txmax, dma0, dma1;
static uint8_t *rxbuf, *txbuf, ctl_setup[8], ctl_data[1024];
static int ctl_n, ctl_at, ctl_stage, host_tog_in, host_tog_out;
static uint32_t clock_;
static void fm1_wdt_feed(void) { if (!(++clock_ & 7u)) fm1_ms++; }

static void mock_ep0(void *p, uint32_t n) { assert(p == ep0buf); dma0 = n; }
static void mock_send(uint32_t ep, void *p, uint32_t n) { assert(ep == 1 && p == ep1tx && n <= 64u); txbuf = p; dma1 = n; }
static void mock_rxbuf(uint32_t ep, void *p) { assert(ep == 1 && !((uintptr_t)p & 3u)); rxbuf = p; }
static void none1(void *p) { (void)p; }
static void none2(uint32_t e, void *p) { (void)e; (void)p; }
static void none3(uint32_t e) { (void)e; }
static void none0(void) {}
static uint32_t line_(void) { return root && root->plugged; }
static void port_reset_(void) { if (root) root->addr = 0, root->config = 0; if (root == &hub) memset(port_on, 0, sizeof port_on); }

static void bulk_in(void)
{
    dev_t *d = at((int)faddr);
    uint32_t n;
    if (!d || d != &stick || !d->config || m.silent) return;   /* no answer: the request stays up */
    assert(rxtype == 0x22 && rxmax);
    if (m.errors) { m.errors--; rxcsr = 0x04; return; }
    if (m.naks) { m.naks--; return; }
    if (d->halt_in) { rxcsr = 0x40; return; }
    assert(host_tog_in == d->tog_in);
    if (stage == 1) {
        n = reply_n - reply_at < 64u ? reply_n - reply_at : 64u;
        memcpy(rxbuf, reply + reply_at, n);
        rxbuf[n] = rxbuf[n + 1] = rxbuf[n + 2] = rxbuf[n + 3] = 0xee;   /* the DMA writes past a packet */
        reply_at += n;
        uint32_t want; memcpy(&want, cbw + 8, 4);
        if (n < 64u || reply_at == want) stage = 2;
        else if (reply_at == reply_n) d->halt_in = 1, stage = 2;
    } else if (stage == 2) {
        uint32_t t = tag + (m.bad_tag ? m.bad_tag--, 5u : 0u);
        memcpy(rxbuf, "USBS", 4); memcpy(rxbuf + 4, &t, 4); memset(rxbuf + 8, 0, 4); rxbuf[12] = (uint8_t)status;
        n = 13, stage = 0;
    } else return;
    d->tog_in ^= 1, host_tog_in ^= 1;
    rxcount = n, rxcsr = 1;
}

static uint32_t mock_rd(uint32_t r)
{
    if (r == 15u) return 0x40;
    if (idx_ == 0) {
        if (r == S_CSR0) return csr0;
        if (r == S_COUNT0) return count0;
        return 0;
    }
    if (r == S_RXCSR1) { if (rxcsr == 0x20) bulk_in(); return rxcsr; }
    if (r == S_RXCOUNT1) return rxcount;
    if (r == S_TXCSR1) return txcsr;
    return 0;
}

static void mock_wr(uint32_t r, uint32_t v)
{
    dev_t *d = at((int)faddr);
    if (r == S_FADDR) faddr = v;
    else if (r == S_INDEX) idx_ = v;
    else if (r == S_POWER && (v & 8u)) port_reset_();
    else if (r == 26u) rxtype = v;
    else if (r == 24u) txtype = v;
    else if (r == S_RXMAXP) rxmax = v;
    else if (r == S_TXMAXP) txmax = v;
    else if (idx_ == 0 && r == S_CSR0) {
        csr0 = 0;
        if (v == 0x0a) {
            memcpy(ctl_setup, ep0buf, 8);
            if (!d) { csr0 = 0x10; return; }
            ctl_n = control(d, ctl_setup, ctl_data), ctl_at = 0;
        } else if (v == 0x20) {
            if (!d || ctl_n < 0) { csr0 = d ? 4 : 0x10; return; }
            count0 = (uint32_t)(ctl_n - ctl_at < 64 ? ctl_n - ctl_at : 64);
            memcpy(ep0buf, ctl_data + ctl_at, count0);
            ctl_at += (int)count0;
            csr0 = 1;
        } else if (v == 0x60) {
            if (!d || ctl_n < 0) { csr0 = d ? 4 : 0x10; return; }
            if (d->next_addr) d->addr = d->next_addr, d->next_addr = 0;
            csr0 = 1;
        }
    } else if (idx_ == 1 && r == S_RXCSR1) {
        if (v & 0x80u) host_tog_in = 0;
        rxcsr = v & 0x20u;
    } else if (idx_ == 1 && r == S_TXCSR1) {
        if (v & 0x40u) host_tog_out = 0;
        txcsr = v & 1u;
        if (!(v & 1u)) return;
        if (!d || d != &stick || m.silent) return;      /* never taken */
        assert(txtype == 0x23 && txmax);
        if (d->halt_out) { txcsr = 0x20; return; }
        assert(host_tog_out == d->tog_out);
        d->tog_out ^= 1, host_tog_out ^= 1;
        assert(stage == 0 && dma1 == 31u);
        memcpy(cbw, txbuf, 31);
        txcsr = 0;
        command();
    }
}
#define sie_wr mock_wr
#define sie_rd mock_rd
#define fm1_usb_ep0_send mock_ep0
#define fm1_usb_ep_send mock_send
#define fm1_usb_ep_rxbuf mock_rxbuf
#define fm1_usb_ep_txbuf none2
#define fm1_usb_ep0_buf none1
#define fm1_usb_host_attach none1
#define fm1_usb_ep_enable none3
#define fm1_usb_host_sie_enable none0
#define fm1_usb_rx_sync none0
#define fm1_usb_reset none0
#define fm1_usb_off none0
#define fm1_usb_line line_
#include "../firmware/src/usb_mic_host.c"

static int fails;
static void check(const char *what, int ok)
{
    printf("usb_drive: %-84s %s\n", what, ok ? "ok" : "FAIL");
    fails += !ok;
}
static void run(uint32_t ms) { uint32_t t = fm1_ms; while (fm1_ms - t < ms) { usb_mic_task(fm1_ms); usb_mic_poll(); fm1_wdt_feed(); } }
static void unplug(void) { stick.plugged = 0; stick.addr = -1; stick.config = stick.halt_in = stick.halt_out = 0; stage = 0; }
static int reads_right(uint32_t lba, uint32_t n)
{
    static uint8_t b[8 * 512 + 8], w[512];
    memset(b, 0xaa, sizeof b);
    if (usb_drive_read(lba, b, n)) return 0;
    for (uint32_t i = 0; i < n; i++) { disk(lba + i, w); if (memcmp(w, b + 512u * i, 512)) return 0; }
    return b[512u * n] == 0xaa;
}

int main(void)
{
    uint32_t gen, k;
    usb_drive_desc_t d;
    check("a drive's descriptors", usb_drive_parse(stick_cfg, sizeof stick_cfg, &d) && d.in == 2 && d.out == 3 && d.cfg == 1);
    for (k = 0; k < sizeof stick_cfg; k++) {            /* cut short, or a length of nothing: no loop, no overrun */
        uint8_t c[32];
        memcpy(c, stick_cfg, 32); c[k] = 0;
        usb_drive_parse(c, 32, &d);
        usb_drive_parse(stick_cfg, k, &d);
    }
    check("a microphone's are not", !usb_drive_parse(mic_cfg, sizeof mic_cfg, &d));

    usb_mic_select(SAMPLE_INPUT_DRIVE);
    run(300);
    check("nothing plugged in: waiting", usb_mic_status() == USB_MIC_WAIT && !usb_drive_gen());
    root = &stick, stick.plugged = 1, m.attention = 1, m.not_ready = 3;
    run(2500);
    gen = usb_drive_gen();
    check("a stick on a powered cable, slow to wake: ready", usb_mic_status() == USB_DRIVE_READY && gen && uh.sectors == DISK);
    check("it reads: one sector, eight, the last", reads_right(0, 1) && reads_right(1234, 8) && reads_right(DISK - 1u, 1));
    k = m.reads;
    check("past the end: refused, not asked for", usb_drive_read(DISK, ep1tx, 1) < 0 && m.reads == k);
    m.errors = 5;
    check("bus errors: asked again", reads_right(77, 8));
    m.naks = 300;
    check("slow to answer", reads_right(78, 8));
    m.fail_reads = 1;
    check("a read refused once: tried again", reads_right(79, 8));
    m.stall_reads = 1;
    check("a read broken off after a sector: tried again", reads_right(80, 8) && uh.drive);
    m.fail_reads = 2;
    { static uint8_t b[4096]; check("refused twice: an error, the drive still there, the next read right", usb_drive_read(81, b, 8) < 0 && usb_drive_gen() == gen && reads_right(82, 8)); }
    m.bad_tag = 1;
    check("out of step: reset, then right", reads_right(83, 8) && m.resets == 1u);
    run(5000);
    check("left alone for 5 s: still ready", usb_drive_gen() == gen && reads_right(84, 8));
    unplug();
    run(1000);
    check("pulled: gone", !usb_drive_gen() && usb_mic_status() == USB_MIC_WAIT);
    stick.plugged = 1;
    run(2500);
    check("plugged in again: another number", usb_drive_gen() && usb_drive_gen() != gen && reads_right(5, 2));
    m.silent = 1;
    { static uint8_t b[512]; uint32_t t = fm1_ms; check("it stops answering: given up in time", usb_drive_read(5, b, 1) < 0 && fm1_ms - t < 5000u && !usb_drive_gen()); }
    m.silent = 0, stage = 0;
    run(3000);
    check("and found again", usb_drive_gen() && reads_right(5, 2));

    unplug(); root = 0; run(500);
    root = &hub, hub.plugged = 1, port_dev[3] = &stick, stick.plugged = 1, port_changed[3] = 1;
    port_dev[1] = &mic, mic.plugged = 1, port_changed[1] = 1;
    run(4000);
    check("behind a powered hub, next to a microphone: ready", usb_drive_gen() && reads_right(9, 8));
    unplug(); port_changed[3] = 1;
    run(6000);
    check("pulled from the hub: noticed with nobody reading", !usb_drive_gen());
    stick.plugged = 1; port_changed[3] = 1;
    run(4000);
    check("back in the hub: ready", usb_drive_gen() && reads_right(9, 8));
    m.media = 0;
    run(2500);
    check("a card pulled from its reader: says so", !usb_drive_gen() && usb_mic_status() == USB_DRIVE_NO_MEDIA);
    m.media = 1, m.attention = 1;
    run(1500);
    check("a card back in", usb_drive_gen() && reads_right(9, 8));
    m.blocks4k = 1, m.attention = 1;
    run(3000);
    check("4 KB sectors: not supported, says so", usb_mic_status() == USB_DRIVE_SECTORS && !usb_drive_gen());
    m.blocks4k = 0;

    root = 0; unplug(); mic.plugged = 1; port_dev[1] = 0;
    run(1000);
    root = &mic;
    run(3000);
    check("a microphone alone: not a drive, says so", usb_mic_status() == USB_MIC_FORMAT && !usb_drive_gen());
    root = 0;
    usb_mic_select(SAMPLE_INPUT_EXT);
    run(100);
    check("SAMPLE IN back to EXT USB: the port is a USB device again", !uh.on && !uh.drive && usb_mic_status() == USB_MIC_OFF);
    check("nothing was ever written to the drive", !m.writes);
    printf("usb drive test: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
