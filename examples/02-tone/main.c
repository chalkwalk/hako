/* SPDX-License-Identifier: MIT */
/* 02 tone: sound. A sine at 440 Hz on both outputs; the TYPE encoder moves it a semitone a
 * detent, OK switches it on and off (it starts silent).
 *
 * The audio runs in blocks of 64 frames (1.33 ms at 48 kHz): audio_block() waits until the next
 * block may be filled and returns it, interleaved left and right, 32-bit; audio_done() hands it
 * over. Everything else in the loop (the controls, app_service, the screen) shares the time
 * between blocks, so it must be quick: draw a few characters a block, never a whole screen. */
#include <math.h>
#define CON_Y0 40
#include "app.h"

#define FS 48000

static void report(int ok)                  /* audio_start_dma's progress, a square a step */
{
    static unsigned step;
    fill(8 + 12 * step++, 28, 8, 8, ok ? C_GREEN : C_RED);
    if (!ok)
        app_halt("audio did not start");
}

int main(void)
{
    struct event e;
    char buf[12];
    float phase = 0, gain = 0.2f;
    int semis = 0, on = 0;                  /* silent until OK: someone may have headphones on */
    unsigned i;

    app_begin();
    text(8, 8, "tone", C_CYAN, C_BLACK);
    audio_start_dma(report);
    con_line(2, "TYPE: pitch  OK: on/off", C_GREY);

    for (;;) {
        float freq = 440.0f * powf(2.0f, semis / 12.0f);
        int32_t *out = audio_block();
        for (i = 0; i < BLOCK_FRAMES; i++) {
            int32_t s = on ? (int32_t)(sinf(phase) * gain * 2147483647.0f) : 0;
            out[2 * i] = out[2 * i + 1] = s;        /* left, right */
            phase += 6.2831853f * freq / FS;
            if (phase > 6.2831853f)
                phase -= 6.2831853f;
        }
        audio_done();

        controls_scan();
        app_service();
        while (controls_event(&e))
            if (e.type == EV_ENC && e.id == ENC_TYPE)
                semis += e.delta;
            else if (e.type == EV_BTN_DOWN && e.id == BTN_OK)
                on = !on;
        con_line(0, on ? "playing" : "silent", on ? C_GREEN : C_GREY);
        con_print(1, 0, fmt_dec(buf, (int)(freq + 0.5f), 0), C_YELLOW);
        con_print(1, strlen(buf), " Hz    ", C_YELLOW);
        con_update(3);
    }
}
