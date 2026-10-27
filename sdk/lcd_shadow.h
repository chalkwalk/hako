/* SPDX-License-Identifier: MIT */
/* LAB (sdk/lab.h), included by lcd.h: a copy of the screen in RAM, for screenshots over
 * USB. The panel can't be read back, so the copy follows the commands: 0x2A/0x2B set the window (four bytes
 * each), 0x2C starts the pixels, which fill it row by row. */
#include "cc.h"
static uint16_t lcd_shadow[W * H] NOINIT;
static unsigned lcd_cmd, lcd_arg, lcd_x0, lcd_x1, lcd_y0, lcd_y1, lcd_x, lcd_y;
static uint16_t lcd_a[4];
/* What was written, row by row, for the video: first and last column, none if first > last.
 * Marked after the pixels, so a row read half drawn is simply sent again. */
static uint16_t lcd_lo[H], lcd_hi[H];

static void lcd_mark(unsigned y)
{
    unsigned hi = lcd_x1 < W ? lcd_x1 : W - 1;
    if (y >= H)
        return;
    if (lcd_lo[y] > lcd_hi[y])
        lcd_lo[y] = lcd_x0, lcd_hi[y] = hi;
    else {
        if (lcd_x0 < lcd_lo[y])
            lcd_lo[y] = lcd_x0;
        if (hi > lcd_hi[y])
            lcd_hi[y] = hi;
    }
}

static void dcs_cmd(uint16_t c)
{
    REG32(LIDD_CS0_ADDR) = c;
    if (lcd_cmd == 0x2C && lcd_x > lcd_x0)  /* the window not filled: its last row */
        lcd_mark(lcd_y);
    lcd_cmd = c;
    lcd_arg = 0;
    if (c == 0x2C)
        lcd_x = lcd_x0, lcd_y = lcd_y0;
}

static void dcs_data(uint16_t d)
{
    REG32(LIDD_CS0_DATA) = d;
    if (lcd_cmd == 0x2C) {
        if (lcd_y <= lcd_y1) {
            if (lcd_x < W && lcd_y < H)
                lcd_shadow[lcd_y * W + lcd_x] = d;
            if (++lcd_x > lcd_x1)
                lcd_mark(lcd_y), lcd_x = lcd_x0, lcd_y++;
        }
    } else if ((lcd_cmd == 0x2A || lcd_cmd == 0x2B) && lcd_arg < 4) {
        lcd_a[lcd_arg++] = d & 0xFF;
        if (lcd_arg == 4) {
            unsigned lo = lcd_a[0] << 8 | lcd_a[1], hi = lcd_a[2] << 8 | lcd_a[3];
            if (lcd_cmd == 0x2A)
                lcd_x0 = lo, lcd_x1 = hi;
            else
                lcd_y0 = lo, lcd_y1 = hi;
        }
    }
}
