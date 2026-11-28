/* SPDX-License-Identifier: MIT */
/* 03 midi: USB MIDI both ways. The unit is a class-compliant USB MIDI device: the keys go out
 * as notes (channel 1, from C3), and what the computer sends is shown, the last few messages,
 * and a note on plays a sine.
 *
 * midi_read() gives one message at a time and its length (status and up to two data bytes);
 * SysEx comes in pieces of up to three bytes, which the SDK also reads for itself (`hako run`,
 * lab mode): this app leaves them alone. midi_send() queues a message; app_service() sends
 * what is queued. */
#include <math.h>
#define CON_Y0 40
#include "app.h"

#define FS 48000

static void report(int ok)
{
    if (!ok)
        app_halt("audio did not start");
}

int main(void)
{
    struct event e;
    uint8_t m[3];
    char line[40];
    float phase = 0, freq = 0;
    unsigned i, n, row = 0, seen = 0;

    app_begin();
    text(8, 8, "midi", C_CYAN, C_BLACK);
    audio_start_dma(report);
    con_line(0, "keys: out  computer: in", C_GREY);

    for (;;) {
        int32_t *out = audio_block();
        for (i = 0; i < BLOCK_FRAMES; i++) {
            out[2 * i] = out[2 * i + 1] = freq > 0 ? (int32_t)(sinf(phase) * 0.2f * 2147483647.0f) : 0;
            phase += 6.2831853f * freq / FS;
            if (phase > 6.2831853f)
                phase -= 6.2831853f;
        }
        audio_done();

        controls_scan();
        while (controls_event(&e))
            if (e.type == EV_KEY_DOWN || e.type == EV_KEY_UP)
                midi_send(e.type == EV_KEY_DOWN ? 0x90 : 0x80, 48 + key_semitone(e.id), 100);
        while ((n = midi_read(m)) != 0) {
            unsigned type = m[0] & 0xF0;
            if (m[0] < 0x80 || m[0] >= 0xF0)
                continue;                   /* SysEx pieces, clock, ... */
            if (type == 0x90 && m[2])
                freq = 440.0f * powf(2.0f, (m[1] - 69) / 12.0f);
            else if (type == 0x80 || type == 0x90)
                freq = 0;
            /* the last six messages, in hex, on rows 2-7 */
            line[0] = 0;
            for (i = 0; i < n; i++) {
                static const char hex[] = "0123456789ABCDEF";
                char *p = line + strlen(line);
                p[0] = hex[m[i] >> 4], p[1] = hex[m[i] & 15], p[2] = ' ', p[3] = 0;
            }
            con_line(2 + row, line, C_YELLOW);
            row = (row + 1) % 6;
            con_print(1, 0, "in ", C_WHITE);
            con_print(1, 3, fmt_dec(line, ++seen, 0), C_WHITE);
        }
        app_service();                      /* after midi_read: what the app left is dropped */
        con_update(3);
    }
}
