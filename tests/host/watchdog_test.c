/* SPDX-License-Identifier: MIT */
/* Host test of sdk/watchdog.h against a model of Timer64P1's registers: wd_start's sequence
 * (davinci_wdt's), kicks doing nothing until it runs, the main loop keeping it fed, and the
 * long tier: an inner loop kicking (even a cycle apart) stops being fed after WD_LONG_S, as
 * does an app that never reaches its main loop. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: watchdog: " __VA_ARGS__); puts(""); exit(1); } } while (0)

static uint32_t regs[16], tscl, feeds;
static uint32_t *reg(uint32_t a)
{
    CHECK(a >= 0x01C21000 && a < 0x01C21040 && !(a & 3), "a write outside Timer64P1: %08x", a);
    return &regs[(a - 0x01C21000) / 4];
}
#define REG32(a)        (*reg(a))
#define TSCL            (tscl)
#define CYCLES_PER_MS   1000u
#include "watchdog.h"

/* WDTCR is set to WDEN (running) before each call: a kick leaves the second key in it */
static void model(void)
{
    feeds += regs[0x28 / 4] == (WD_KEY1 | WD_WDEN);
}

static unsigned fed_for(unsigned ms, unsigned per_kick_cycles, int main_loop)
{
    unsigned before, t = 0, stop = 0;
    while (t < ms * CYCLES_PER_MS) {
        before = feeds;
        tscl += per_kick_cycles, t += per_kick_cycles;
        regs[0x28 / 4] = WD_WDEN;
        main_loop ? wd_alive() : wd_kick();
        model();
        if (feeds == before) {
            stop = t;
            break;
        }
    }
    return stop ? stop / CYCLES_PER_MS : 0; /* when it stopped being fed, 0 if it never did */
}

int main(void)
{
    /* not started: a kick writes nothing */
    wd_kick();
    CHECK(regs[0x28 / 4] == 0, "a kick before wd_start wrote WDTCR");

    CHECK(wd_start(8) == 1, "wd_start");
    CHECK(regs[0x24 / 4] == 0xB, "TGCR %x (want 64-bit watchdog, both halves out of reset)", regs[0x24 / 4]);
    CHECK(regs[0x20 / 4] == 0x80, "TCR %x (want ENAMODE12 continuous)", regs[0x20 / 4]);
    CHECK(((uint64_t)regs[0x1C / 4] << 32 | regs[0x18 / 4]) == 8ull * 24000000, "period");
    CHECK(regs[0x28 / 4] == (WD_KEY1 | WD_WDEN), "WDTCR not active");
    regs[0x28 / 4] = WD_WDEN;               /* it reads back as enabled from now on */
    CHECK(wd_start(8) == 0, "a second wd_start reprogrammed it");

    /* a main loop: 100 s of blocks, each round wd_alive and a few inner kicks */
    {
        unsigned b, k, before = feeds;
        for (b = 0; b < 75000; b++) {
            for (k = 0; k < 3; k++) {
                tscl += 444;
                regs[0x28 / 4] = WD_WDEN;
                wd_kick();
                model();
            }
            regs[0x28 / 4] = WD_WDEN;
            wd_alive();
            model();
        }
        CHECK(feeds - before == 4 * 75000, "the main loop was not fed throughout (%u)", feeds - before);
    }
    /* then stuck in an inner loop that kicks every cycle: fed for 30 s, then not */
    {
        unsigned t = fed_for(60000, 1, 0);
        CHECK(t >= WD_LONG_S * 1000 && t <= WD_LONG_S * 1000 + 1, "inner loop: feeding stopped at %u ms", t);
    }
    /* a fresh app (its own state) that never reaches its main loop, kicking each ms */
    memset(&wd, 0, sizeof wd);
    {
        unsigned t = fed_for(60000, 1000, 0);
        CHECK(t >= WD_LONG_S * 1000 && t <= WD_LONG_S * 1000 + 2, "start-up loop: feeding stopped at %u ms", t);
    }
    puts("PASS: watchdog: start sequence, kicks only once running, main loop fed, inner loops and start-up loops let it fire after 30 s");
    return 0;
}
