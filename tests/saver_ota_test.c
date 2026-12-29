/* SPDX-License-Identifier: GPL-3.0-only */
/* Does this firmware's own updater (firmware/src/ota.c) take the helper the Save page hands it (web/saver)?
 *   cc -o saver_ota_test tests/saver_ota_test.c && ./saver_ota_test IMAGE LOADER_LEN take|refuse
 * IMAGE is what the page serves (web/saver/test.mjs writes it). "take": staged whole, the update record committed, no
 * other byte of the flash changed. "refuse": nothing changed at all. */
#define main ota_test_main
#include "ota_test.c"
#undef main
int main(int argc, char **argv)
{
    static uint8_t was[sizeof nor];
    FILE *f = fopen(argv[1], "rb");
    int rc, take = argc > 3 && !strcmp(argv[3], "take");
    uint32_t i, out = 0, in = 0;
    if (!f || argc < 4) return 2;
    logical = malloc(0x200000);
    logical_len = fread(logical, 1, 0x200000, f);
    fclose(f);
    reset_dev();
    for (i = 0; i < sizeof nor; i++) nor[i] = i >= T_AREA && i < T_AREA_HI ? 0xFF : (uint8_t)(i * 31u + (i >> 8));
    memcpy(was, nor, sizeof nor);
    rc = ota_session();
    for (i = 0; i < sizeof nor; i++)
        if (nor[i] != was[i]) { if (i >= T_AREA && i < T_AREA_HI) in++; else out++; }
    printf("rc %d, committed %d, %u bytes changed in the update area, %u outside, %u reads\n", rc, committed, in, out, requests);
    if (out || bad_erase) return 1;
    return take ? !(rc == 0 && committed && in > (uint32_t)atoi(argv[2]) / 2u) : !(rc < 0 && !committed && !in);
}
