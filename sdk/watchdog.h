/* SPDX-License-Identifier: MIT */
/* The watchdog: Timer64P1 in 64-bit watchdog mode resets the chip if it is not kicked in
 * time, so a hung app comes back through the bootloader (to what is flashed: the loader,
 * then the launcher) instead of needing a hand on the power switch. It is there so testing
 * from the computer (lab mode) can go on after an app locks up.
 *
 * Who starts it: the launcher, just before it runs an app sent over USB MIDI (RAM-run, the
 * testing path; `hako run`). Once started it can't be stopped except by
 * a reset, so everything that may run afterwards must kick it, the launcher included if
 * the app goes back to it. Apps started from the disk run without it.
 *
 * Two tiers:
 *   short (wd_start's seconds, 8)   nothing kicked: a hard hang, a crash, interrupts off in
 *                                   a loop, the audio DMA stopped (audio_block() waits)
 *   long (WD_LONG_S, 30 s)          kicks still come but the app's main loop hasn't been
 *                                   round: stuck in an inner loop that calls power_poll()
 *                                   (a livelock). After it, wd_kick() stops kicking.
 * wd_kick() is the inner kick: power_poll() (lcd.h) and the flash busy-wait (spiflash_wr.h)
 * call it, so every app has it. wd_alive() is the main loop's checkpoint (each app calls
 * it once a time round, after its power_poll()). The long tier counts from an app's first
 * kick, so an app stuck before its main loop (a start-up failure that loops on
 * power_poll()) is reset too, and an app without wd_alive() is reset after WD_LONG_S. Each
 * app has its own copy of this state: a new app starts counting afresh.
 *
 * The sequence is the one Linux's davinci_wdt uses on this chip family: the timer's clock
 * is the 24 MHz oscillator (AUXCLK) [as davinci_wdt on da850; not yet seen on the unit].
 * Needs REG32, TSCL, CYCLES_PER_MS and <stdint.h> first (lcd.h, spiflash.h). */

#ifndef WATCHDOG_H
#define WATCHDOG_H

#define WD_BASE         0x01C21000          /* Timer64P1 */
#define WD_TIM12        (WD_BASE + 0x10)
#define WD_TIM34        (WD_BASE + 0x14)
#define WD_PRD12        (WD_BASE + 0x18)
#define WD_PRD34        (WD_BASE + 0x1C)
#define WD_TCR          (WD_BASE + 0x20)
#define WD_TGCR         (WD_BASE + 0x24)
#define WD_WDTCR        (WD_BASE + 0x28)
#define WD_WDEN         (1u << 14)
#define WD_KEY0         (0xA5C6u << 16)
#define WD_KEY1         (0xDA7Eu << 16)
#define WD_CLOCK        24000000u
#ifndef WD_LONG_S
#define WD_LONG_S       30u                 /* the main loop away longer than this: a livelock */
#endif

static struct {
    unsigned counting;                      /* kicked since this app started */
    uint32_t last;                          /* TSCL at the last kick */
    uint32_t away_ms, away_cycles;          /* since wd_alive() (or the first kick): ms + the rest */
} wd;

static int wd_running(void) { return (REG32(WD_WDTCR) & WD_WDEN) != 0; }

static void wd_feed(void)
{
    REG32(WD_WDTCR) = WD_KEY0 | WD_WDEN;
    REG32(WD_WDTCR) = WD_KEY1 | WD_WDEN;
}

/* The inner kick: kicks unless the main loop has been away for WD_LONG_S. Time is summed
 * from TSCL deltas, the cycles left over carried (kicks microseconds apart still add up);
 * TSCL wraps every 11.5 s, but kicks come far more often, or the short tier has fired. */
static void wd_kick(void)
{
    uint32_t now = TSCL;                    /* timed even without the watchdog: rescue.h watches it */
    if (!wd.counting) {
        wd.counting = 1;
        wd.away_ms = wd.away_cycles = 0;
    } else {
        wd.away_cycles += now - wd.last;
        wd.away_ms += wd.away_cycles / CYCLES_PER_MS;
        wd.away_cycles %= CYCLES_PER_MS;
    }
    wd.last = now;
    if (wd.away_ms > WD_LONG_S * 1000u || !wd_running())
        return;                             /* a livelock: let it fire */
    wd_feed();
}

/* The main loop's checkpoint: call once a time round it, after power_poll(). */
static void wd_alive(void)
{
    wd.counting = 1;
    wd.away_ms = wd.away_cycles = 0;
    wd.last = TSCL;
    if (wd_running())
        wd_feed();
}

/* Start it: a reset if not kicked for `seconds`. Returns 0 if it was already running (then
 * only kicked: its period can't change until a reset). */
static int wd_start(unsigned seconds)
{
    uint64_t ticks = (uint64_t)seconds * WD_CLOCK;
    if (wd_running()) {
        wd_feed();
        return 0;
    }
    REG32(WD_TCR) = 0;                      /* disabled, internal clock */
    REG32(WD_TGCR) = 0;                     /* both halves in reset */
    REG32(WD_TGCR) = 2u << 2 | 3;           /* TIMMODE 64-bit watchdog, TIM12RS and TIM34RS out of reset */
    REG32(WD_TIM12) = 0;
    REG32(WD_TIM34) = 0;
    REG32(WD_PRD12) = (uint32_t)ticks;
    REG32(WD_PRD34) = (uint32_t)(ticks >> 32);
    REG32(WD_TCR) = 2u << 6;                /* ENAMODE12: continuous */
    REG32(WD_WDTCR) = WD_KEY0 | WD_WDEN;    /* pre-active: the registers are now locked */
    REG32(WD_WDTCR) = WD_KEY1 | WD_WDEN;    /* active: counting */
    return 1;
}

#endif
