/* SPDX-License-Identifier: MIT */
/* The launcher's menu: the apps found, and how the screen draws them (the header, the list, the
 * status and hint lines). Apart from main.c so a host test can draw it too (tests/host/menu.c),
 * for a look without a unit. Needs text.h's text() and text_dec(), fill(), W and the colours. */
#ifndef MENU_H
#define MENU_H

#include <string.h>

#define LINE(n)         (2 + 18 * (n))
#define LIST_FIRST      2                   /* the list: lines 2 to 13 */
#define LIST_LINES      12
#define MAX_APPS        64
#define NAME_LEN        32
static char apps[MAX_APPS][NAME_LEN];       /* "NAME.APP", "SYNTH/SYNTH.APP"; "0:/NAME.APP", "0:/SYNTH/SYNTH.APP" on the stick */
static uint32_t app_size[MAX_APPS];
static unsigned napps, sel, top;
static char back[16];                       /* an app to go back to as it was (launch.h, sdk/resume.h): first in the list */
#define BACK            (back[0] != 0)      /* the list's line 0 is it */
#define NITEMS          (napps + BACK)
static char def[NAME_LEN];                  /* the default app, from LAUNCH.TXT */

/* What the status line says while a computer has the disk (one line: 7 pixels a letter) */
#define MENU_USB_DISK   "USB disk: copy app folders, eject"

static const char *last_status;             /* for OPEN's NAK: why run() came back */
static void status(const char *s, uint16_t colour)
{
    last_status = s;
    fill(0, LINE(15), W, 15, C_BLACK);
    text(8, LINE(15), s, colour, C_BLACK);
}

/* An entry's name in the list: a folder's name, or the file's */
static const char *app_label(const char *e, char *out)
{
    const char *p = !strncmp(e, "0:/", 3) ? e + 3 : e, *slash = strchr(p, '/');
    unsigned n = slash ? (unsigned)(slash - p) : strlen(p);
    memcpy(out, p, n), out[n] = 0;
    return out;
}

static void draw_list(void)
{
    unsigned i;
    if (sel < top)
        top = sel;
    if (sel >= top + LIST_LINES)
        top = sel - LIST_LINES + 1;
    for (i = 0; i < LIST_LINES; i++) {
        unsigned k = top + i, y = LINE(LIST_FIRST + i), x;
        uint16_t bg = k == sel && k < NITEMS ? C_BLUE : C_BLACK;
        fill(0, y - 1, W, 17, bg);
        if (k >= NITEMS)
            continue;
        if (BACK && k == 0) {               /* the app left by three clicks, as it was */
            x = text(8, y, "< back to ", C_GREEN, bg);
            text(x, y, back, C_GREEN, bg);
            continue;
        }
        k -= BACK;
        {
            char l[NAME_LEN];
            if (!strncmp(apps[k], "0:", 2)) {   /* the stick's */
                x = text(8, y, app_label(apps[k], l), C_CYAN, bg);
                x = text(x, y, " usb", C_GREY, bg);
            } else
                x = text(8, y, app_label(apps[k], l), C_WHITE, bg);
        }
        if (!strcmp(apps[k], def))
            text(x, y, " *", C_YELLOW, bg);
        x = text(150, y, "", C_GREY, bg);
        x = text_dec(x, y, (app_size[k] + 1023) / 1024, C_GREY, bg);
        text(x, y, " KB", C_GREY, bg);
    }
    if (!NITEMS)
        text(8, LINE(LIST_FIRST), "no apps on the disk", C_GREY, C_BLACK);
}

static void menu_header(void)
{
    unsigned x = text(8, LINE(0), "Hako", C_CYAN, C_BLACK);
    text(x, LINE(0), " " HAKO_VERSION, BGR565(140, 140, 140), C_BLACK);
}

static void menu_hint(void)
{
    text(8, LINE(16), "OK start  TYPE choose  - reset", C_GREY, C_BLACK);
}

#endif
