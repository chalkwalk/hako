/* SPDX-License-Identifier: MIT */
/* Host test of sdk/controls.h's scan: the matrix through fake GPIO registers. A press posts at
 * once; a release only after CTL_RELEASE up samples running, so a chattering contact
 * (down-up-down within ~18 ms) is one press, while a person's quickest repeat is two. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t regs[8];
#define REG32(a)        regs[a]
#define PAIR_OUT(p)     (2 * (p))
#define PAIR_IN(p)      (2 * (p) + 1)
#include "controls.h"

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: controls: " __VA_ARGS__); puts(""); exit(1); } } while (0)

static uint8_t key_rows[5], btn_rows[4];    /* what is pressed now */
static unsigned downs[64], ups[64];

/* One scan call: the row driven by the last call is read, as on the unit. */
static void step(void)
{
    struct event e;
    unsigned r = scan_row;
    regs[PAIR_IN(2)] = r < 5 ? (uint32_t)key_rows[r] << 16 : btn_rows[r - 5];
    controls_scan();
    while (controls_event(&e)) {
        unsigned id = e.type == EV_KEY_DOWN || e.type == EV_KEY_UP ? e.id : 40 + e.id;
        if (e.type == EV_KEY_DOWN || e.type == EV_BTN_DOWN)
            downs[id]++;
        else if (e.type == EV_KEY_UP || e.type == EV_BTN_UP)
            ups[id]++;
    }
}
static void ms(unsigned n) { while (n--) step(); }       /* a call a millisecond */
static void key(unsigned id, int on)
{
    if (on) key_rows[id / 8] |= 1u << id % 8; else key_rows[id / 8] &= ~(1u << id % 8);
}
static void btn(unsigned id, int on)
{
    if (on) btn_rows[id / 4] |= 1u << id % 4; else btn_rows[id / 4] &= ~(1u << id % 4);
}

int main(void)
{
    unsigned k = 13, b = BTN_OK, i;
    controls_init();
    ms(50);
    key(k, 1), ms(60), key(k, 0), ms(60);           /* a plain press */
    CHECK(downs[k] == 1 && ups[k] == 1, "a press: %u down, %u up", downs[k], ups[k]);
    key(k, 1), ms(40);                              /* chatter while held: up 10 ms, twice */
    for (i = 0; i < 2; i++)
        key(k, 0), ms(10), key(k, 1), ms(30);
    key(k, 0), ms(60);
    CHECK(downs[k] == 2 && ups[k] == 2, "chatter: %u down, %u up (want one press more)", downs[k], ups[k]);
    key(k, 1), ms(40), key(k, 0), ms(45), key(k, 1), ms(40), key(k, 0), ms(60);   /* a quick repeat */
    CHECK(downs[k] == 4 && ups[k] == 4, "a repeat 85 ms apart: %u down, %u up", downs[k], ups[k]);
    btn(b, 1), ms(40), btn(b, 0), ms(8), btn(b, 1), ms(40), btn(b, 0), ms(60);    /* a button chatters */
    CHECK(downs[40 + b] == 1 && ups[40 + b] == 1, "button chatter: %u down, %u up", downs[40 + b], ups[40 + b]);
    key(k, 1), ms(3);                               /* the press comes within a scan */
    CHECK(downs[k] == 5, "a press waited: %u", downs[k]);
    key(k, 0), ms(60);
    puts("PASS: controls (sdk/controls.h): a press at once, a release after 3 up samples; chatter is one press, a quick repeat two");
    return 0;
}
