/* SPDX-License-Identifier: MIT */
/* 05 usbhost: the unit as a USB host. Plug a class-compliant MIDI keyboard (or a USB-to-DIN
 * cable) into the unit's USB port through an OTG adapter: its notes play a sine here, and the
 * unit's own keys go out to it. A USB stick shows its size and root files.
 *
 * APP_USB_DUAL: the port is a device while a computer is on it (so `hako run` and lab mode
 * still reach the app) and turns host by itself when the computer goes (usbhost_auto). While it
 * is the host, the computer can't reach the unit: three clicks go back to the launcher.
 * usbhost_poll() must run at least once a millisecond. LIBS_05-usbhost := usbhost fatfs. */
#include <math.h>
#include <stdio.h>
#define CON_Y0 40
#define APP_USB_DUAL
#include "app.h"
#include "ffdisk.h"

#define FS 48000

static FATFS fs;
static int mounted;

static void report(int ok)
{
    if (!ok)
        app_halt("audio did not start");
}

static void stick(void)
{
    DIR d;
    FILINFO fi;
    char line[40];
    unsigned row = 4;
    if (usbh.msc_addr && !mounted && f_mount(&fs, "0:", 1) == FR_OK) {
        mounted = 1;
        snprintf(line, sizeof line, "stick: %lu MB", (unsigned long)((uint64_t)usbh.msc_blocks * usbh.msc_block_size >> 20));
        con_line(3, line, C_CYAN);
        if (f_opendir(&d, "0:/") == FR_OK) {
            while (row < 9 && f_readdir(&d, &fi) == FR_OK && fi.fname[0])
                con_line(row++, fi.fname, C_YELLOW);
            f_closedir(&d);
        }
    } else if (!usbh.msc_addr && mounted) {
        f_unmount("0:");
        mounted = 0;
        for (row = 3; row < 9; row++)
            con_line(row, "", C_WHITE);
    }
}

int main(void)
{
    struct event e;
    uint8_t m[3];
    char line[40];
    float phase = 0, freq = 0;
    unsigned i, blocks = 0;

    app_begin();
    text(8, 8, "usb host", C_CYAN, C_BLACK);
    audio_start_dma(report);
    usbhost_auto(1);                        /* host when no computer is on the port */

    for (;;) {
        int32_t *out = audio_block();       /* 1.33 ms a block: usbhost_poll once a block */
        for (i = 0; i < BLOCK_FRAMES; i++) {
            out[2 * i] = out[2 * i + 1] = freq > 0 ? (int32_t)(sinf(phase) * 0.2f * 2147483647.0f) : 0;
            phase += 6.2831853f * freq / FS;
            if (phase > 6.2831853f)
                phase -= 6.2831853f;
        }
        audio_done();

        usbhost_poll();
        controls_scan();
        while (controls_event(&e))
            if (usbh_host_role && (e.type == EV_KEY_DOWN || e.type == EV_KEY_UP))
                usbh_midi_send(e.type == EV_KEY_DOWN ? 0x90 : 0x80, 48 + key_semitone(e.id), 100);
        while (midi_read(m)) {              /* from the keyboard as host, the computer as device */
            if ((m[0] & 0xF0) == 0x90 && m[2])
                freq = 440.0f * powf(2.0f, (m[1] - 69) / 12.0f);
            else if ((m[0] & 0xF0) == 0x80 || (m[0] & 0xF0) == 0x90)
                freq = 0;
        }
        if (usbh_host_role)
            usbh_midi_flush();
        app_service();

        if (++blocks % 64 == 0) {           /* the state, every 85 ms */
            con_line(0, usbh_host_role ? "host" : "device (a computer)", usbh_host_role ? C_GREEN : C_WHITE);
            snprintf(line, sizeof line, usbh.midi_idx != 0xFF ? "MIDI in %u out %u" : "no MIDI device",
                     usbh.midi_in, usbh.midi_out);
            con_line(1, line, C_WHITE);
            stick();
        }
        con_update(3);
    }
}
