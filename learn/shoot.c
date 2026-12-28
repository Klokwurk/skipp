/* SPDX-License-Identifier: GPL-3.0-only */
/* Learn Skipp's pictures of the USB recorder: the browser build with the recorder in it (Try Skipp has none: a page gets
 * no USB), fed by web/learn/shoot.mjs in place of the USB side, as tests/library_test.c and tests/drive_file_test.c do.
 *   web/learn/shoot.sh */
#define FELUCCA_SAMPLER 1
#define FELUCCA_USB_MIC 1
#include <stdint.h>
#include <strings.h>
static void fm1_wdt_feed(void);
static unsigned shoot_input, shoot_gen;
static int usb_audio_can_receive(void) { return shoot_input == 0u; }
static void usb_audio_switch(unsigned mode, unsigned ms) { (void)mode; (void)ms; }
static void usb_mic_select(unsigned input) { shoot_input = input; }
static unsigned usb_mic_status(void);
static unsigned usb_drive_gen(void) { return shoot_input == 2u ? shoot_gen : 0u; }
static uint8_t shoot_img[16u << 20];
static int usb_drive_read(unsigned lba, unsigned char *b, unsigned n)
{
    if (!usb_drive_gen() || lba + n > sizeof shoot_img / 512u)
        return -1;
    __builtin_memcpy(b, shoot_img + lba * 512u, n * 512u);
    return 0;
}
static int sample_record_input(uint32_t pressed, uint32_t notes);
static uint32_t sample_record_can(uint32_t *pads, uint32_t *full);
static uint8_t sr_files_stale;                          /* (ui_sample_record.c) */
#include "../emu/felucca_web.c"
#include "../../firmware/src/sample_record_store.c"
#include "../../firmware/src/ui_sample_record.c"
static unsigned usb_mic_status(void) { return shoot_input != 2u ? USB_MIC_OFF : shoot_gen ? USB_DRIVE_READY : USB_MIC_WAIT; }
EXPORT uint8_t *shoot_drive(void) { return shoot_img; }
EXPORT void shoot_plug(uint32_t in) { shoot_gen = in ? shoot_gen + 1u : 0u; }
EXPORT void shoot_usb(uint32_t on) { sample_record_usb((int)on); }
static int16_t shoot_pcm_buf[256];
EXPORT int16_t *shoot_pcm(void) { return shoot_pcm_buf; }
EXPORT void shoot_feed(uint32_t frames) { sample_record_pcm(shoot_pcm_buf, frames); }
