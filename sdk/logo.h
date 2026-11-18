/* SPDX-License-Identifier: MIT */
/* The name, large, for a start-up screen that has nothing else to say yet, and what it is in small
 * letters under it. fill() and text() straight to the panel: it needs only the LCD up (include
 * after text.h). */
#ifndef LOGO_H
#define LOGO_H

#define LOGO_SCALE      8
#define LOGO_Y          96
#define LOGO_H_PX       (7 * LOGO_SCALE + 12 + 3 * 15)
#define LOGO_ACCENT     BGR565(243, 195, 74)    /* amber */
#define LOGO_DIM        BGR565(140, 140, 140)

static void logo_show(void)
{
    static const uint8_t name[4][7] = {     /* "Hako", 5 x 7 each, a row a byte, bit 4 leftmost */
        { 17, 17, 17, 31, 17, 17, 17 }, { 0, 0, 14, 1, 15, 17, 15 },
        { 16, 16, 18, 20, 24, 20, 18 }, { 0, 0, 14, 17, 17, 17, 14 },
    };
    static const char *const small[3] = { "a firmware platform for", "the Sonicware ELZ_1", "unofficial: not by Sonicware" };
    int i, r, k, x0 = (W - 23 * LOGO_SCALE) / 2, y = LOGO_Y + 7 * LOGO_SCALE + 12;
    for (i = 0; i < 4; i++)
        for (r = 0; r < 7; r++)
            for (k = 0; k < 5; k++)
                if (name[i][r] >> (4 - k) & 1)
                    fill(x0 + (i * 6 + k) * LOGO_SCALE, LOGO_Y + r * LOGO_SCALE, LOGO_SCALE, LOGO_SCALE,
                         i == 3 ? LOGO_ACCENT : C_WHITE);
    for (i = 0; i < 3; i++, y += 15)
        text((W - 7 * (int)strlen(small[i])) / 2, y, small[i], i == 2 ? LOGO_DIM : C_WHITE, C_BLACK);
}

static void logo_clear(void) { fill(0, LOGO_Y, W, LOGO_H_PX, C_BLACK); }

#endif
