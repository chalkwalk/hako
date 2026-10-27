/* SPDX-License-Identifier: MIT */
/* Text on the panel for the standalone apps, in a 15 px fixed font: 6 px glyphs plus a
 * 1 px gap, so 7 px per character, 34 characters per line. font15.h is X11 misc-fixed
 * 6x13 (public domain) in a 6x15 cell with the baseline at row 11: no one else's artwork.
 * Include after lcd.h. */
#include <string.h>
#include "font15.h"

/* Draw s at (x, y), straight to the panel; returns the x after the last glyph.
 * Characters outside 0x20-0x7E are drawn as '?'. No wrapping. */
static unsigned text(unsigned x, unsigned y, const char *s, uint16_t fg, uint16_t bg)
{
    for (; *s; s++) {
        unsigned ch = (unsigned char)*s, c, r, w;
        if (ch < 0x20 || ch > 0x7E)
            ch = '?';
        ch -= 0x20;
        w = FONT15_W[ch];
        if (x + w + 1 > W)
            break;
        lcd_window(x, y, w + 1, FONT15_H);  /* row by row, left to right */
        for (r = 0; r < FONT15_H; r++) {
            for (c = 0; c < w; c++)
                dcs_data(FONT15_COLS[ch][c] >> r & 1 ? fg : bg);
            dcs_data(bg);                   /* 1 px gap: the glyphs fill all 6 columns */
        }
        x += w + 1;
    }
    return x;
}

/* v as `digits` hex digits (most significant first); returns the next x. */
static unsigned text_hex(unsigned x, unsigned y, uint32_t v, unsigned digits, uint16_t fg, uint16_t bg)
{
    char buf[9];
    unsigned i;
    if (digits > 8)
        digits = 8;
    for (i = 0; i < digits; i++)
        buf[i] = "0123456789ABCDEF"[v >> 4 * (digits - 1 - i) & 15];
    buf[digits] = 0;
    return text(x, y, buf, fg, bg);
}

/* v in decimal; returns the next x. */
static unsigned text_dec(unsigned x, unsigned y, uint32_t v, uint16_t fg, uint16_t bg)
{
    char buf[11];
    unsigned i = sizeof buf - 1;
    buf[i] = 0;
    do
        buf[--i] = '0' + v % 10;
    while (v /= 10);
    return text(x, y, buf + i, fg, bg);
}

/* A character grid drawn a few cells at a time, for apps that must not stall (a full line
 * takes about 2 ms to draw; an audio block is 1.33 ms). con_print() only changes the grid;
 * con_update(n) draws up to n changed cells. Cell (row, col) is at x = 7 × col,
 * y = CON_Y0 + 18 × row (15 px glyphs, 3 px between lines). */
#ifndef CON_Y0
#define CON_Y0          0
#endif
#define CON_COLS        (W / 7)
#define CON_ROWS        ((H - CON_Y0) / 18)

static char con_want[CON_ROWS][CON_COLS], con_shown[CON_ROWS][CON_COLS];
static uint16_t con_fg[CON_ROWS][CON_COLS];

/* Write s at (row, col) in colour fg; text past the end of the row is dropped. */
static void con_print(unsigned row, unsigned col, const char *s, uint16_t fg)
{
    if (row >= CON_ROWS)
        return;
    for (; *s && col < CON_COLS; s++, col++) {
        if (con_want[row][col] != *s || con_fg[row][col] != fg)
            con_shown[row][col] = 0;        /* redraw */
        con_want[row][col] = *s;
        con_fg[row][col] = fg;
    }
}

/* A whole row from col 0: s, then blanks to the end, so a shorter line leaves nothing behind. */
static void con_line(unsigned row, const char *s, uint16_t fg)
{
    char pad[CON_COLS + 1];
    unsigned n = strlen(s);
    if (n > CON_COLS)
        n = CON_COLS;
    memcpy(pad, s, n);
    memset(pad + n, ' ', CON_COLS - n);
    pad[CON_COLS] = 0;
    con_print(row, 0, pad, fg);
}

/* Draw up to n cells that differ from the screen; returns how many were drawn. */
static unsigned con_update(unsigned n)
{
    static unsigned at;                     /* where the last search stopped */
    unsigned drawn = 0, looked;
    for (looked = 0; looked < CON_ROWS * CON_COLS && drawn < n; looked++) {
        unsigned r = at / CON_COLS, c = at % CON_COLS;
        at = (at + 1) % (CON_ROWS * CON_COLS);
        if (con_want[r][c] && con_shown[r][c] != con_want[r][c]) {
            char s[2] = { con_want[r][c], 0 };
            text(7 * c, CON_Y0 + 18 * r, s, con_fg[r][c], C_BLACK);
            con_shown[r][c] = con_want[r][c];
            drawn++;
        }
    }
    return drawn;
}

/* Small formatting helpers for con_print: v in decimal, with a sign if sign is set. */
static const char *fmt_dec(char *buf, int v, int sign)
{
    char tmp[12];
    unsigned i = 0, u = v < 0 ? -v : v;
    do
        tmp[i++] = '0' + u % 10;
    while (u /= 10);
    {
        char *p = buf;
        if (v < 0)
            *p++ = '-';
        else if (sign)
            *p++ = '+';
        while (i)
            *p++ = tmp[--i];
        *p = 0;
    }
    return buf;
}
