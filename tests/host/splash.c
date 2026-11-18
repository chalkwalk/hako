/* SPDX-License-Identifier: MIT */
/* The launcher's splash (sdk/logo.h) drawn into memory and written as a PPM, to look at without
 * a unit: tests/host/splash OUT.ppm. Also checks nothing is drawn outside what logo_clear clears. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define W 240
#define H 320
#define BGR565(r, g, b) ((uint16_t)(((b) >> 3) << 11 | ((g) >> 2) << 5 | (r) >> 3))
#define C_BLACK BGR565(0, 0, 0)
#define C_WHITE BGR565(255, 255, 255)
static uint16_t fb[H][W];
static unsigned wx, wy, ww, wh, wn;
static void lcd_window(unsigned x, unsigned y, unsigned w, unsigned h) { wx = x, wy = y, ww = w, wh = h, wn = 0; }
static void dcs_data(uint16_t c)
{
    unsigned x = wx + wn % ww, y = wy + wn / ww;
    wn++;
    if (x < W && y < H)
        fb[y][x] = c;
}
static void fill(unsigned x0, unsigned y0, unsigned w, unsigned h, uint16_t c)
{
    unsigned x, y;
    for (y = y0; y < y0 + h && y < H; y++)
        for (x = x0; x < x0 + w && x < W; x++)
            fb[y][x] = c;
}
#include "text.h"
#include "logo.h"

int main(int argc, char **argv)
{
    unsigned x, y, outside = 0;
    logo_show();
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            outside += fb[y][x] && (y < LOGO_Y || y >= LOGO_Y + LOGO_H_PX);
    if (argc > 1) {
        FILE *f = fopen(argv[1], "wb");
        fprintf(f, "P6 %d %d 255\n", W, H);
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++) {
                uint16_t c = fb[y][x];
                fputc((c & 31) << 3, f), fputc((c >> 5 & 63) << 2, f), fputc((c >> 11) << 3, f);
            }
        fclose(f);
    }
    logo_clear();
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            outside += fb[y][x] != 0;
    printf("%s splash: %u pixels left after logo_clear\n", outside ? "FAIL" : "ok", outside);
    return outside != 0;
}
