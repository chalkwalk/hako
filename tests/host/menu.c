/* SPDX-License-Identifier: MIT */
/* The launcher's menu (launcher/menu.h) drawn into memory and written as a PPM, to look at without
 * a unit (and for the README and the site): tests/host/menu OUT.ppm. Three apps, Shuttle the
 * default and chosen, STOCK, and one on a USB stick. Checks the header, the chosen line in blue,
 * the default's star, the stick's app marked, the hint and status lines, and nothing drawn below
 * the status line. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define W 240
#define H 320
#define BGR565(r, g, b) ((uint16_t)(((b) >> 3) << 11 | ((g) >> 2) << 5 | (r) >> 3))
#define C_BLACK  BGR565(0, 0, 0)
#define C_WHITE  BGR565(255, 255, 255)
#define C_RED    BGR565(255, 0, 0)
#define C_GREEN  BGR565(0, 255, 0)
#define C_BLUE   BGR565(0, 0, 255)
#define C_YELLOW BGR565(255, 255, 0)
#define C_CYAN   BGR565(0, 255, 255)
#define C_GREY   BGR565(32, 32, 32)
#define HAKO_VERSION "0.2.0"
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
#include "../../launcher/menu.h"

static unsigned count(unsigned y0, unsigned y1, uint16_t c)
{
    unsigned x, y, n = 0;
    for (y = y0; y < y1 && y < H; y++)
        for (x = 0; x < W; x++)
            n += fb[y][x] == c;
    return n;
}

int main(int argc, char **argv)
{
    unsigned x, y, bad = 0;
    strcpy(apps[0], "SHUTTLE/SHUTTLE.APP"), app_size[0] = 640000;
    strcpy(apps[1], "STOCK/STOCK.APP"), app_size[1] = 229584;
    strcpy(apps[2], "0:/TONE/TONE.APP"), app_size[2] = 143512;
    napps = 3, sel = 0;
    strcpy(def, "SHUTTLE/SHUTTLE.APP");
    menu_header();
    draw_list();
    menu_hint();
    status(MENU_USB_DISK, C_GREY);

#define WANT(c, ...) do { if (!(c)) { printf("FAIL menu: " __VA_ARGS__); printf("\n"); bad++; } } while (0)
    WANT(count(LINE(0), LINE(0) + 15, C_CYAN) > 20, "the header's \"Hako\" not cyan");
    WANT(count(LINE(2) - 1, LINE(2) + 16, C_BLUE) > 1000, "the chosen line (Shuttle) not blue");
    WANT(count(LINE(3) - 1, LINE(3) + 16, C_BLUE) == 0, "STOCK's line blue too");
    WANT(count(LINE(2), LINE(2) + 15, C_YELLOW) > 5, "the default's star missing");
    WANT(count(LINE(4), LINE(4) + 15, C_CYAN) > 20, "the stick's app not cyan");
    WANT(count(LINE(16), LINE(16) + 15, C_GREY) > 20, "the hint line missing");
    WANT(8 + 7 * strlen(MENU_USB_DISK) <= W, "the USB disk's status line wider than the screen: %u px",
         (unsigned)(8 + 7 * strlen(MENU_USB_DISK)));
    WANT(count(LINE(17), H, C_BLACK) == (H - LINE(17)) * W, "something drawn below the hint line");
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
    printf("%s menu: the launcher's list drawn, three apps, Shuttle chosen and the default\n", bad ? "FAIL" : "ok");
    return bad != 0;
}
