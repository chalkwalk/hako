/* SPDX-License-Identifier: MIT */
/* App template: the smallest app that uses most of sdk/. Copy this folder to
 * examples/NN-name/ (or your own tree), `make`, then `hako run work/apps/name/APP.BIN`.
 *
 * It plays one sine voice from the keys or USB MIDI, shows the last event, sends the keys to
 * USB MIDI, shows the input level, serves the USB disk to the computer, and SAVE writes the
 * event count to TEMPLATE.TXT (refused while the computer has the disk mounted).
 * sdk/app.h gives it what every app has: the power button (hold 1 s: off; three clicks: the
 * launcher), USB, the soft restart and lab mode. */
#include <math.h>
#include <string.h>
#define CON_Y0 40                           /* console below a 40 px title band */
#include "app.h"                            /* the foundation: USB, disk, power, launcher, lab */

#define FS              48000

static float phase, freq;                   /* the one voice; freq 0 = silent */
static unsigned events;

static void report(int ok)                  /* audio_start_dma's progress: 9 steps */
{
    static unsigned step;
    fill(8 + 12 * step++, 8, 8, 8, ok ? C_GREEN : C_RED);
    if (!ok)
        app_halt("audio did not start");
}

static void note(int midi, int on)
{
    freq = on ? 440.0f * powf(2.0f, (midi - 69) / 12.0f) : 0.0f;
}

static void save(void)
{
    struct fatw_file w;
    char buf[12];
    const char *s = fmt_dec(buf, events, 0);
    int ok;
    if (msc.mounted) {                      /* the computer caches the FAT: eject it first */
        con_print(3, 0, "eject the USB disk", C_RED);
        return;
    }
    fat_invalidate();                       /* the computer may have written the disk */
    ok = fat_mount() == 0 && fatw_begin() == 0 && fatw_create("TEMPLATE.TXT", &w)
          && fatw_write(&w, (const uint8_t *)s, strlen(s)) && fatw_close(&w);
    con_print(3, 0, ok ? "saved TEMPLATE.TXT" : "save failed       ", ok ? C_GREEN : C_RED);
}

int main(void)
{
    struct event e;
    uint8_t m[3];
    char buf[12];
    unsigned i, blocks = 0;

#if HANG_TEST == 1                          /* tests of the start-up guards (RAM-run only): */
    for (;;)                                /* hung before app_begin: sdk/gcc/start.c's guard */
        ;
#endif
    app_begin();
#if HANG_TEST == 2
    for (;;)                                /* hung before the main loop: rescue.h's RESCUE_START_MS */
        ;
#endif
    audio_start_dma(report);
    fill(0, 0, W, CON_Y0, C_BLACK);
    text(8, 8, "template", C_CYAN, C_BLACK);
    con_print(0, 0, "keys or MIDI play; SAVE writes", C_GREY);

    for (;;) {
        int32_t *out = audio_block();       /* 1.33 ms to fill it and do everything else */
        const int32_t *in = audio_input();
        int32_t peak = 0;
        for (i = 0; i < BLOCK_FRAMES; i++) {
            int32_t s = (int32_t)(sinf(phase) * 0.25f * 2147483647.0f);
            phase += 6.2831853f * freq / FS;
            if (phase > 6.2831853f)
                phase -= 6.2831853f;
            out[2 * i] = out[2 * i + 1] = freq > 0 ? s : 0;
            if (in[2 * i] > peak)
                peak = in[2 * i];
        }
        audio_done();

        controls_scan();                    /* one matrix row per call */
        app_service();
        while (controls_event(&e)) {
            events++;
            if (e.type == EV_KEY_DOWN || e.type == EV_KEY_UP) {
                int n = 48 + key_semitone(e.id);
                note(n, e.type == EV_KEY_DOWN);
                midi_send(e.type == EV_KEY_DOWN ? 0x90 : 0x80, n, 100);
            } else if (e.type == EV_BTN_DOWN && e.id == BTN_SAVE)
                save();
            leds(1u << (events % 5));
            con_print(1, 0, "event ", C_WHITE);
            con_print(1, 6, fmt_dec(buf, events, 0), C_YELLOW);
        }
        while (midi_read(m))
            if ((m[0] & 0xE0) == 0x80)      /* note on or off */
                note(m[1], (m[0] & 0xF0) == 0x90 && m[2]);

        if (++blocks % 64 == 0) {           /* the input level, every 85 ms */
            con_print(2, 0, "input peak ", C_WHITE);
            con_print(2, 11, fmt_dec(buf, peak >> 16, 0), C_YELLOW);
            con_print(2, 11 + strlen(buf), "     ", C_YELLOW);
        }
        con_update(3);                      /* a few characters per block */
    }
}
