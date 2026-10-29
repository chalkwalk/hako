/* SPDX-License-Identifier: MIT */
/* The soft restart: when an app sent over USB MIDI hangs, go back to the launcher's menu
 * without a reset. A chip reset (watchdog.h) switches the unit off: the power hold, GP4[12]
 * (website/docs/hardware.md, "Controls"), drops with the GPIOs. So a timer interrupt watches the same
 * kicks as the watchdog and, before it would fire, stops the audio and USB and jumps to
 * the flashed loader, as app_reload() does, with GP4[12] still held. The watchdog stays as
 * the backstop for what an interrupt can't reach (interrupts off, the CPU wedged).
 *
 *   Timer64P0, 64-bit, every RESCUE_TICK_MS -> event RESCUE_EVENT -> CPU INT4 (INTMUX1)
 *   rescue_isr:  no kick for RESCUE_SHORT_MS (4 s, the watchdog's is 8 s), or the main
 *                loop away for WD_LONG_S - 2 s: the interrupt returns into rescue_now()
 *   rescue_now:  interrupts off; Timer64P0, the audio DMA, McASP and USB stopped; the
 *                mailbox says "(RESCUE)"; the loader's entry (read when armed: no flash
 *                access here). The launcher then shows its menu.
 *
 * Armed by sdk/app.h's app_begin() for every app (the hang check from its main loop's
 * first app_service(); before it, the start-up's limit: RESCUE_START_MS from app_begin() to
 * the main loop, the watchdog's long tier less 2 s, as long as a start-up could last under
 * the watchdog anyway), else by reload_poll() once it sees the watchdog running (an app the
 * launcher started from MIDI). The same interrupt switches the unit off when the power
 * button is held RESCUE_POWER_MS, whatever the app is doing. app_reload() and the
 * launcher's jumps turn it off first, since the next app overwrites the vectors. The vectors are built in RAM (32-bit instructions, no
 * compact ones: each entry is a 32-byte fetch packet) and tested on the computer
 * (tests/host/rescue_test.c disassembles them). Event 4 = T64P0_TINT12 is from the C6748
 * event map [from memory; rescue_arm(0) checks it on the unit through IFR, interrupts
 * still off]. */

#ifndef RESCUE_H
#define RESCUE_H

#define RT_BASE         0x01C20000          /* Timer64P0 */
#define RT_TIM12        (RT_BASE + 0x10)
#define RT_TIM34        (RT_BASE + 0x14)
#define RT_PRD12        (RT_BASE + 0x18)
#define RT_PRD34        (RT_BASE + 0x1C)
#define RT_TCR          (RT_BASE + 0x20)
#define RT_TGCR         (RT_BASE + 0x24)
#define RT_INTCTLSTAT   (RT_BASE + 0x44)
#define RT_PRDINTEN12   1u
#define RT_PRDINTSTAT12 2u
#define DSPINTC_INTMUX1 0x01800104          /* events for CPU INT4-7, 7 bits each */
#define RESCUE_EVENT    4                   /* T64P0_TINT12 */
#define RESCUE_INT      4                   /* the CPU interrupt it goes to */
#define RESCUE_TICK_MS  100
#ifndef RESCUE_SHORT_MS
#define RESCUE_SHORT_MS 4000
#endif
#if RESCUE_SHORT_MS > 11000
#error "RESCUE_SHORT_MS: TSCL wraps every 11.5 s, so a longer hang is never seen"
#endif
#ifndef RESCUE_START_MS
#define RESCUE_START_MS (WD_LONG_S * 1000u - 2000u)  /* app_begin() to the first app_service() */
#endif
#define RESCUE_POWER_MS 2000                /* the power button held this long: off, from the interrupt */
#ifndef RESCUE_LIVE
#define RESCUE_LIVE     1                   /* 0: mapped only, interrupts off (to check the mapping) */
#endif

/* The vector entries (GNU as for tic6x, little-endian): */
#define VI_STW_B10      0x053c54f6u         /* stw .d2t2 b10, *b15--[2] */
#define VI_MVKL_B10     0x0500002au         /* mvkl .s2 cst16, b10 (cst16 in bits 22:7) */
#define VI_MVKH_B10     0x0500006au         /* mvkh .s2 cst16, b10 */
#define VI_B_B10        0x00280362u         /* b .s2 b10 */
#define VI_LDW_B10      0x053c52e6u         /* ldw .d2t2 *++b15[2], b10 */
#define VI_NOP4         0x00006000u
#define VI_NOP5         0x00008000u
#define VI_NOP          0x00000000u
#define VI_B_IRP        0x001800e2u         /* b .s2 irp */
#define VI_B_NRP        0x001c00e2u         /* b .s2 nrp */

/* 16 entries of 8 words: INT4 branches to isr (B10 saved around it, restored in the
 * branch's delay slots), NMI returns through NRP, the rest return through IRP. */
static void rescue_vectors_build(uint32_t *t, uint32_t isr)
{
    unsigned v, k;
    for (v = 0; v < 16; v++) {
        uint32_t *e = t + 8 * v;
        for (k = 0; k < 8; k++)
            e[k] = VI_NOP;
        if (v == RESCUE_INT) {
            e[0] = VI_STW_B10;
            e[1] = VI_MVKL_B10 | (isr & 0xFFFF) << 7;
            e[2] = VI_MVKH_B10 | (isr >> 16) << 7;
            e[3] = VI_B_B10;
            e[4] = VI_LDW_B10;
            e[5] = VI_NOP4;
        } else {
            e[0] = v == 1 ? VI_B_NRP : VI_B_IRP;
            e[1] = VI_NOP5;
        }
    }
}

#ifndef RESCUE_HOST                         /* the rest is the unit's */

static uint32_t rescue_vecs[128] ALIGNED(1024);   /* ISTP: 1 KB aligned */

static struct {
    unsigned armed, live;                   /* live: interrupts on (else only mapped, for checking) */
    volatile unsigned watch;                /* the hang check on: the app's main loop runs */
    uint32_t loader;                        /* the loader's entry, read when armed; 0: none */
    volatile unsigned ticks;                /* interrupts taken */
    unsigned held;                          /* ticks the power button has been down */
    unsigned starting;                      /* ticks since armed, while the main loop hasn't started */
} rescue;

static void rescue_off(void)
{
    if (!rescue.armed)
        return;
    CREG_SET(CSR, CSR & ~1u);               /* GIE */
    CREG_SET(IER, IER & ~(1u << RESCUE_INT));
    REG32(RT_TCR) = 0;
    REG32(RT_INTCTLSTAT) = RT_PRDINTSTAT12; /* disabled, and nothing pending */
    CREG_SET(ICR, 1u << RESCUE_INT);
    rescue.armed = 0;
}

static void rescue_now(void)
{
    CREG_SET(CSR, CSR & ~1u);
    CREG_SET(IER, 0);
    REG32(RT_TCR) = 0;
    REG32(RT_INTCTLSTAT) = RT_PRDINTSTAT12;
    audio_dma_forget();                     /* no more audio DMA, nor any to start again (audio_hw.h) */
    REG32(GBLCTL) = 0;                      /* McASP0 stopped */
#ifdef RESCUE_HOOK
    RESCUE_HOOK();                          /* the app's: it will want to know, when it next starts */
#endif
    launch_write(LAUNCH_NONE, "(RESCUE)", 0);
    usb_disconnect();
    delay_ms(20);
    REG32(0x01845040u) = 1;                   /* L1DWB, L2WB: BOOT_STEP's word reaches DDR */
    while (REG32(0x01845040u) & 1)
        ;
    REG32(0x01845000u) = 1;
    while (REG32(0x01845000u) & 1)
        ;
    ((void (*)(void))rescue.loader)();      /* _c_int00: its own stack; never returns */
    for (;;)
        ;
}

/* The power button held RESCUE_POWER_MS while the app doesn't look (power_poll() acts at
 * 1 s): off, as power_poll() does; on USB power the unit stays on, so then the launcher. */
static void rescue_power(void)
{
    power_off();
    if (rescue.loader)
        rescue_now();
    for (;;)
        power_poll();
}

/* Each tick, in the interrupt: if the app has hung, the interrupt returns into rescue_now;
 * if the power button has been held, into rescue_power. */
#ifdef CC_GCC
__attribute__((used))
#else
static
#endif
/* Where the app was when it hung (the interrupted code's address), for the launcher's line */
#ifdef BOOT_PC_ADDR
#define RESCUE_NOTE_PC() (*(volatile uint32_t *)BOOT_PC_ADDR = IRP)
#else
#define RESCUE_NOTE_PC() ((void)0)
#endif
void rescue_tick(void)
{
#ifdef RESCUE_TICK_HOOK
    RESCUE_TICK_HOOK();                     /* (a user call out of time) */
#endif
    uint32_t since = (TSCL - wd.last) / CYCLES_PER_MS;  /* since the last kick */
    REG32(RT_INTCTLSTAT) = RT_PRDINTEN12 | RT_PRDINTSTAT12;   /* acknowledged, still enabled */
    rescue.ticks++;
    if (power_off_busy)
        return;
    if (!(REG32(PAIR_IN(2)) & PWR_BUTTON)) {        /* down */
        if (++rescue.held >= RESCUE_POWER_MS / RESCUE_TICK_MS) {
            rescue.held = 0;
            CREG_SET(IRP, (uint32_t)rescue_power);
            return;
        }
    } else
        rescue.held = 0;
    if (!rescue.watch) {                    /* still starting: a bad module or song may hang it here */
        if (rescue.loader && ++rescue.starting > RESCUE_START_MS / RESCUE_TICK_MS)
            RESCUE_NOTE_PC(), CREG_SET(IRP, (uint32_t)rescue_now);
        return;
    }
    if (rescue.loader && wd.counting
        && (since > RESCUE_SHORT_MS || wd.away_ms + since > WD_LONG_S * 1000u - 2000u))
        RESCUE_NOTE_PC(), CREG_SET(IRP, (uint32_t)rescue_now);   /* return into it, not into the hung code */
}

/* GCC has no interrupt functions on C6x: this saves every register a C call may change
 * (A0-A9, A16-A31, B0-B9 with B3, B16-B31; the callee keeps the rest) and B14, which it
 * sets to the app's own (code it interrupts need not have it: a module's own), calls
 * rescue_tick and returns through IRP, which it may have changed. The vector (rescue_vectors_build)
 * has already put B10 back. ILC and RILC too: rescue_tick has no loop today, but a hook
 * (RESCUE_TICK_HOOK) or a later compiler may make an SPLOOP of one, and the code it interrupts
 * may be in one (2026-11-16, a review). */
void rescue_isr(void);
__asm__(
    "        .text\n"
    "        .global rescue_isr\n"
    "rescue_isr:\n"
    "        addk    .s2     -224, b15\n"
    "        nop     1\n"
    "        stw     .d2t1  a0, *+b15(4)\n"
    "        stw     .d2t1  a1, *+b15(8)\n"
    "        stw     .d2t1  a2, *+b15(12)\n"
    "        stw     .d2t1  a3, *+b15(16)\n"
    "        stw     .d2t1  a4, *+b15(20)\n"
    "        stw     .d2t1  a5, *+b15(24)\n"
    "        stw     .d2t1  a6, *+b15(28)\n"
    "        stw     .d2t1  a7, *+b15(32)\n"
    "        stw     .d2t1  a8, *+b15(36)\n"
    "        stw     .d2t1  a9, *+b15(40)\n"
    "        stw     .d2t1  a16, *+b15(44)\n"
    "        stw     .d2t1  a17, *+b15(48)\n"
    "        stw     .d2t1  a18, *+b15(52)\n"
    "        stw     .d2t1  a19, *+b15(56)\n"
    "        stw     .d2t1  a20, *+b15(60)\n"
    "        stw     .d2t1  a21, *+b15(64)\n"
    "        stw     .d2t1  a22, *+b15(68)\n"
    "        stw     .d2t1  a23, *+b15(72)\n"
    "        stw     .d2t1  a24, *+b15(76)\n"
    "        stw     .d2t1  a25, *+b15(80)\n"
    "        stw     .d2t1  a26, *+b15(84)\n"
    "        stw     .d2t1  a27, *+b15(88)\n"
    "        stw     .d2t1  a28, *+b15(92)\n"
    "        stw     .d2t1  a29, *+b15(96)\n"
    "        stw     .d2t1  a30, *+b15(100)\n"
    "        stw     .d2t1  a31, *+b15(104)\n"
    "        stw     .d2t2  b0, *+b15(108)\n"
    "        stw     .d2t2  b1, *+b15(112)\n"
    "        stw     .d2t2  b2, *+b15(116)\n"
    "        stw     .d2t2  b3, *+b15(120)\n"
    "        stw     .d2t2  b4, *+b15(124)\n"
    "        stw     .d2t2  b5, *+b15(128)\n"
    "        stw     .d2t2  b6, *+b15(132)\n"
    "        stw     .d2t2  b7, *+b15(136)\n"
    "        stw     .d2t2  b8, *+b15(140)\n"
    "        stw     .d2t2  b9, *+b15(144)\n"
    "        stw     .d2t2  b16, *+b15(148)\n"
    "        stw     .d2t2  b17, *+b15(152)\n"
    "        stw     .d2t2  b18, *+b15(156)\n"
    "        stw     .d2t2  b19, *+b15(160)\n"
    "        stw     .d2t2  b20, *+b15(164)\n"
    "        stw     .d2t2  b21, *+b15(168)\n"
    "        stw     .d2t2  b22, *+b15(172)\n"
    "        stw     .d2t2  b23, *+b15(176)\n"
    "        stw     .d2t2  b24, *+b15(180)\n"
    "        stw     .d2t2  b25, *+b15(184)\n"
    "        stw     .d2t2  b26, *+b15(188)\n"
    "        stw     .d2t2  b27, *+b15(192)\n"
    "        stw     .d2t2  b28, *+b15(196)\n"
    "        stw     .d2t2  b29, *+b15(200)\n"
    "        stw     .d2t2  b30, *+b15(204)\n"
    "        stw     .d2t2  b31, *+b15(208)\n"
    "        stw     .d2t2  b14, *+b15(212)\n"
    "        mvc     .s2     ilc, b0\n"
    "        mvc     .s2     rilc, b1\n"
    "        stw     .d2t2  b0, *+b15(216)\n"
    "        stw     .d2t2  b1, *+b15(220)\n"
    "        mvkl    .s2     __c6xabi_DSBT_BASE, b14\n"
    "        mvkh    .s2     __c6xabi_DSBT_BASE, b14\n"
    "        callp   .s2     rescue_tick, b3\n"
    "        ldw     .d2t2  *+b15(216), b0\n"
    "        ldw     .d2t2  *+b15(220), b1\n"
    "        nop     4\n"
    "        mvc     .s2     b0, ilc\n"
    "        mvc     .s2     b1, rilc\n"
    "        ldw     .d2t1  *+b15(4), a0\n"
    "        ldw     .d2t1  *+b15(8), a1\n"
    "        ldw     .d2t1  *+b15(12), a2\n"
    "        ldw     .d2t1  *+b15(16), a3\n"
    "        ldw     .d2t1  *+b15(20), a4\n"
    "        ldw     .d2t1  *+b15(24), a5\n"
    "        ldw     .d2t1  *+b15(28), a6\n"
    "        ldw     .d2t1  *+b15(32), a7\n"
    "        ldw     .d2t1  *+b15(36), a8\n"
    "        ldw     .d2t1  *+b15(40), a9\n"
    "        ldw     .d2t1  *+b15(44), a16\n"
    "        ldw     .d2t1  *+b15(48), a17\n"
    "        ldw     .d2t1  *+b15(52), a18\n"
    "        ldw     .d2t1  *+b15(56), a19\n"
    "        ldw     .d2t1  *+b15(60), a20\n"
    "        ldw     .d2t1  *+b15(64), a21\n"
    "        ldw     .d2t1  *+b15(68), a22\n"
    "        ldw     .d2t1  *+b15(72), a23\n"
    "        ldw     .d2t1  *+b15(76), a24\n"
    "        ldw     .d2t1  *+b15(80), a25\n"
    "        ldw     .d2t1  *+b15(84), a26\n"
    "        ldw     .d2t1  *+b15(88), a27\n"
    "        ldw     .d2t1  *+b15(92), a28\n"
    "        ldw     .d2t1  *+b15(96), a29\n"
    "        ldw     .d2t1  *+b15(100), a30\n"
    "        ldw     .d2t1  *+b15(104), a31\n"
    "        ldw     .d2t2  *+b15(108), b0\n"
    "        ldw     .d2t2  *+b15(112), b1\n"
    "        ldw     .d2t2  *+b15(116), b2\n"
    "        ldw     .d2t2  *+b15(120), b3\n"
    "        ldw     .d2t2  *+b15(124), b4\n"
    "        ldw     .d2t2  *+b15(128), b5\n"
    "        ldw     .d2t2  *+b15(132), b6\n"
    "        ldw     .d2t2  *+b15(136), b7\n"
    "        ldw     .d2t2  *+b15(140), b8\n"
    "        ldw     .d2t2  *+b15(144), b9\n"
    "        ldw     .d2t2  *+b15(148), b16\n"
    "        ldw     .d2t2  *+b15(152), b17\n"
    "        ldw     .d2t2  *+b15(156), b18\n"
    "        ldw     .d2t2  *+b15(160), b19\n"
    "        ldw     .d2t2  *+b15(164), b20\n"
    "        ldw     .d2t2  *+b15(168), b21\n"
    "        ldw     .d2t2  *+b15(172), b22\n"
    "        ldw     .d2t2  *+b15(176), b23\n"
    "        ldw     .d2t2  *+b15(180), b24\n"
    "        ldw     .d2t2  *+b15(184), b25\n"
    "        ldw     .d2t2  *+b15(188), b26\n"
    "        ldw     .d2t2  *+b15(192), b27\n"
    "        ldw     .d2t2  *+b15(196), b28\n"
    "        ldw     .d2t2  *+b15(200), b29\n"
    "        ldw     .d2t2  *+b15(204), b30\n"
    "        ldw     .d2t2  *+b15(208), b31\n"
    "        ldw     .d2t2  *+b15(212), b14\n"
    "        nop     4\n"
    "        addk    .s2     224, b15\n"
    "        b       .s2     irp\n"
    "        nop     5\n"
);

/* Arm it (live = 0: the timer and the mapping only, interrupts off; IFR shows whether the
 * event arrives). Without a loader to go back to (another firmware), only the power button.
 * The hang check waits for rescue.watch: set here, or later by sdk/app.h's main loop. */
static int rescue_arm(unsigned live)
{
    uint64_t prd = (uint64_t)RESCUE_TICK_MS * (WD_CLOCK / 1000u);
    if (rescue.armed)
        return 0;
    rescue.loader = launch_loader_entry();
    rescue.watch = 1;
    rescue.held = 0;
    rescue.starting = 0;
    rescue_vectors_build(rescue_vecs, (uint32_t)rescue_isr);
    REG32(0x01845044) = 1;                  /* new code in RAM: L1DWBINV, L2WBINV, L1PINV */
    while (REG32(0x01845044) & 1)
        ;
    REG32(0x01845004) = 1;
    while (REG32(0x01845004) & 1)
        ;
    REG32(0x01845028) = 1;
    while (REG32(0x01845028) & 1)
        ;
    REG32(RT_TCR) = 0;
    REG32(RT_TGCR) = 0;
    REG32(RT_TGCR) = 3;                     /* 64-bit general purpose, both halves out of reset */
    REG32(RT_TIM12) = 0;
    REG32(RT_TIM34) = 0;
    REG32(RT_PRD12) = (uint32_t)prd;
    REG32(RT_PRD34) = (uint32_t)(prd >> 32);
    REG32(RT_INTCTLSTAT) = RT_PRDINTEN12 | RT_PRDINTSTAT12;
    REG32(DSPINTC_INTMUX1) = (REG32(DSPINTC_INTMUX1) & ~0x7Fu) | RESCUE_EVENT;  /* INT4's byte */
    CREG_SET(ISTP, (uint32_t)rescue_vecs);
    CREG_SET(ICR, 1u << RESCUE_INT);
    REG32(RT_TCR) = 2u << 6;                /* ENAMODE12 continuous */
    rescue.armed = 1;
    rescue.live = live;
    if (live) {
        CREG_SET(IER, IER | 1u << RESCUE_INT | 2u);   /* INT4 and NMIE (maskable ones need it) */
        CREG_SET(CSR, CSR | 1u);            /* GIE */
    }
    return 1;
}

/* For lab text: whether INT4 is flagged (it stays flagged while interrupts are off). */
static unsigned rescue_ifr(void) { return IFR >> RESCUE_INT & 1; }

#endif
#endif
