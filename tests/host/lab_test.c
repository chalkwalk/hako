/* SPDX-License-Identifier: MIT */
/* Host test of sdk/lab.h with lcd.h's screen copy: draw through the DCS commands, then
 * ask for a screenshot, the console text, the CRC and an injected key, and decode the
 * USB MIDI packets that come out. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: lab: " __VA_ARGS__); puts(""); exit(1); } } while (0)

/* lcd.h's part: the panel registers go nowhere, the copy is kept as on the unit */
#define W 240
#define H 320
#define LAB
static uint32_t fake_reg;
#define REG32(a) fake_reg
#define LIDD_CS0_ADDR 0
#define LIDD_CS0_DATA 0
#include "lcd_shadow.h"

static void lcd_window(unsigned x0, unsigned y0, unsigned w, unsigned h)
{
    dcs_cmd(0x2A); dcs_data(x0 >> 8); dcs_data(x0 & 0xFF); dcs_data((x0 + w - 1) >> 8); dcs_data((x0 + w - 1) & 0xFF);
    dcs_cmd(0x2B); dcs_data(y0 >> 8); dcs_data(y0 & 0xFF); dcs_data((y0 + h - 1) >> 8); dcs_data((y0 + h - 1) & 0xFF);
    dcs_cmd(0x2C);
}

static void fill(unsigned x0, unsigned y0, unsigned w, unsigned h, uint16_t c)
{
    unsigned x, y;
    lcd_window(x0, y0, w, h);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            dcs_data(c);
}

/* controls.h's part */
static void (*controls_hook)(uint8_t type, uint8_t id, int8_t delta);
static int posted_type = -1, posted_id, posted_delta;
static void post(uint8_t type, uint8_t id, int8_t delta)
{
    if (controls_hook)
        controls_hook(type, id, delta);
    posted_type = type, posted_id = id, posted_delta = delta;
}

/* text.h's part */
#define CON_ROWS 17
#define CON_COLS 34
static char con_want[CON_ROWS][CON_COLS];

/* usbmidi.h's part: what is flushed is collected */
static uint8_t midi_tx[64];
static unsigned midi_tx_len;
static uint8_t sent[1 << 20];
static unsigned nsent;
static void midi_flush(void)
{
    memcpy(sent + nsent, midi_tx, midi_tx_len);
    nsent += midi_tx_len;
    midi_tx_len = 0;
}

#include "lab.h"

/* The SysEx messages in the packets, one after another: message k into m (body after the
 * 5-byte head, before F7). */
static uint8_t bytes[1 << 20];
static unsigned nbytes, rd;
static void unpack(void)
{
    static const uint8_t len[16] = { 0, 0, 2, 3, 3, 1, 2, 3, 3, 3, 3, 3, 2, 2, 3, 1 };
    unsigned i, k;
    for (i = 0; i < nsent; i += 4)
        for (k = 0; k < len[sent[i] & 15]; k++)
            bytes[nbytes++] = sent[i + 1 + k];
    nsent = 0;
}

static int next_msg(uint8_t *m)
{
    unsigned n = 0;
    while (rd < nbytes && bytes[rd] != 0xF0)
        rd++;
    if (rd + 6 > nbytes)
        return -1;
    CHECK(!memcmp(bytes + rd, "\xF0\x7D\x45\x4C\x5A", 5), "a message without our head");
    rd += 5;
    while (bytes[rd] != 0xF7)
        m[n++] = bytes[rd++];
    rd++;
    return n;
}

static void run(const uint8_t *cmd, unsigned n)
{
    unsigned i;
    lab_command(cmd, n);
    for (i = 0; i < 20000 && (lab.len || lab.text_row >= 0 || lab.shot_y >= 0 || lab.crc || lab.ev_head != lab.ev_tail); i++)
        lab_poll();
    unpack();
}

int main(void)
{
    static uint8_t m[4096];
    uint16_t want[W];
    unsigned y, x, rows = 0;
    int n;
    /* a picture: a gradient background, a box */
    for (y = 0; y < H; y++)
        fill(0, y, W, 1, (uint16_t)(y * 200 + 7));
    fill(30, 40, 50, 20, 0xF800);
    strcpy(con_want[3], "hello lab");

    run((const uint8_t *)"\x10", 1);
    n = next_msg(m);
    CHECK(n > 0 && m[0] == 0x50 && !memcmp(m + 1, "lab 1", 5), "HELLO");

    run((const uint8_t *)"\x13\x00\x00\x40\x02", 5);          /* rows 0..319 */
    for (;;) {
        n = next_msg(m);
        CHECK(n > 0, "the screenshot ended early at row %u", rows);
        if (m[0] == 0x5F)
            break;
        CHECK(m[0] == 0x53, "a row message");
        y = m[1] | m[2] << 7;
        {
            uint8_t px[W * 2];
            unsigned i = 3, out = 0, k;
            while (i < (unsigned)n) {
                unsigned top = m[i++];
                for (k = 0; k < 7 && i < (unsigned)n; k++, i++)
                    px[out++] = m[i] | (top >> k & 1) << 7;
            }
            CHECK(out == W * 2, "row %u: %u bytes", y, out);
            for (x = 0; x < W; x++)
                want[x] = (x >= 30 && x < 80 && y >= 40 && y < 60) ? 0xF800 : (uint16_t)(y * 200 + 7);
            CHECK(!memcmp(px, want, sizeof want), "row %u differs from what was drawn", y);
        }
        rows++;
    }
    CHECK(rows == H, "%u rows", rows);

    run((const uint8_t *)"\x12", 1);
    for (y = 0; y < CON_ROWS; y++) {
        n = next_msg(m);
        CHECK(n == 2 + CON_COLS && m[0] == 0x52 && m[1] == y, "text row %u", y);
        if (y == 3)
            CHECK(!memcmp(m + 2, "hello lab ", 10), "text row 3: %.34s", m + 2);
    }

    run((const uint8_t *)"\x14", 1);
    n = next_msg(m);
    {
        uint32_t c = 0, w = lab_crc32((const uint8_t *)lcd_shadow, sizeof lcd_shadow);
        for (x = 0; x < 5; x++)
            c |= (uint32_t)m[1 + x] << (7 * x);
        CHECK(n == 6 && m[0] == 0x54 && c == w, "CRC");
    }

    /* forward on, a key injected (not forwarded back), a real event forwarded */
    run((const uint8_t *)"\x15\x01", 2);
    CHECK(next_msg(m) == 3 && m[0] == 0x40, "FORWARD ack");
    run((const uint8_t *)"\x11\x03\x0F\x40", 4);              /* EV_BTN_DOWN, BTN_OK */
    CHECK(next_msg(m) == 3 && m[0] == 0x40, "KEY ack");
    CHECK(posted_type == 3 && posted_id == 15 && posted_delta == 0, "KEY not posted");
    post(5, 1, -1);                                            /* EV_ENC, ENC_1, -1 */
    run((const uint8_t *)"", 0);
    n = next_msg(m);
    CHECK(n == 4 && m[0] == 0x56 && m[1] == 5 && m[2] == 1 && m[3] == 63, "forwarded event");
    CHECK(next_msg(m) < 0, "the injected key came back");
    puts("PASS: lab: screenshot equals what was drawn, text, CRC, key injection, forwarding");
    return 0;
}
