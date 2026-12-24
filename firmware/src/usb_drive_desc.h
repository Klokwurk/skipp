/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

typedef struct { uint8_t cfg, iface, in, out; } usb_drive_desc_t;

/* Mass storage, SCSI transparent command set, bulk-only transport (08/06/50), alternate setting 0, with full-speed
 * 64-byte bulk endpoints both ways. */
static int usb_drive_parse(const uint8_t *d, uint32_t len, usb_drive_desc_t *out)
{
    usb_drive_desc_t m = {0};
    uint32_t pos, n, on = 0;
    if (len < 9u || d[0] != 9u || d[1] != 2u || !d[5])
        return 0;
    for (pos = 9; pos + 2u <= len; pos += n) {
        const uint8_t *p = d + pos;
        n = p[0];
        if (n < 2u || n > len - pos)
            return 0;
        if (p[1] == 4u && n >= 9u) {
            on = p[5] == 8u && p[6] == 6u && p[7] == 0x50u && !p[3];
            m = (usb_drive_desc_t){d[5], p[2], 0, 0};
        } else if (on && p[1] == 5u && n >= 7u && (p[3] & 3u) == 2u && (p[2] & 15u) && p[4] == 64u && !p[5]) {
            if (p[2] & 0x80u)
                m.in = p[2] & 15u;
            else
                m.out = p[2] & 15u;
            if (m.in && m.out) {
                *out = m;
                return 1;
            }
        }
    }
    return 0;
}
