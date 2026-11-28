/* SPDX-License-Identifier: MIT */
/* 01 hello: the smallest app. Text on the screen, the controls as they are pressed, and the
 * main loop every app has: app_begin() once, then app_service() round and round.
 *
 * app_service() is what keeps an app reachable: USB (so `hako run` can replace it), the power
 * button (hold 1 s: off; three quick clicks: back to the launcher), the watchdog and lab mode
 * (`hako screen text` reads the console rows written here). Call it at least every few ms. */
#define CON_Y0 40                           /* the console's rows start under a 40 px title */
#include "app.h"

static const char *const type_name[] = { "", "key down", "key up", "button down", "button up", "encoder" };

int main(void)
{
    struct event e;
    char buf[12];
    unsigned count = 0;

    app_begin();                            /* the board, the screen (black), the controls, USB */
    text(8, 12, "hello, Hako", C_CYAN, C_BLACK);    /* straight to the screen, once */
    con_line(0, "press anything", C_WHITE);         /* the console: drawn a little at a time */

    for (;;) {
        controls_scan();                    /* one row of the key matrix a call */
        app_service();
        while (controls_event(&e)) {
            count++;
            con_line(1, type_name[e.type], C_YELLOW);
            con_print(1, 13, fmt_dec(buf, e.id, 0), C_YELLOW);
            if (e.type == EV_ENC)
                con_print(1, 17, e.delta > 0 ? "+1" : "-1", C_YELLOW);
            con_print(2, 0, "events ", C_WHITE);
            con_print(2, 7, fmt_dec(buf, count, 0), C_WHITE);
        }
        con_update(8);                      /* up to 8 characters drawn a time round */
        delay_ms(1);                        /* about a millisecond a time round */
    }
}
