/* SPDX-License-Identifier: MIT */
/* The C side of crt0.S for apps built by GCC: .bss cleared, the start-up guard armed, the
 * constructors run (C++
 * statics, if any), main; and what newlib needs of the system: memory for malloc (its
 * printf uses it for %f), from the end of the image to the end of the app's DDR, and
 * stand-ins for the file calls its stdio refers to (snprintf never makes them). */
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include "cc.h"
#define RESCUE_HOST                         /* rescue.h: only its vector builder and registers */
#include "rescue.h"

extern char __bss_start[], __bss_end[], __heap_start[], __heap_end[];
extern void (*__init_array_start[])(void), (*__init_array_end[])(void);
int main(void);

/* The start-up guard: an app that hangs before its main loop (where sdk/rescue.h arms the
 * soft restart) would otherwise sit there: sent over USB MIDI, until the watchdog resets the
 * chip, which switches the unit off; started from the disk (no watchdog), for ever, and the
 * next power-on starts it again. So before main, Timer64P0 interrupts every 100 ms as
 * rescue.h's does. Over MIDI (the watchdog running: the launcher started it for this app)
 * its handler reads the watchdog's own counter (back to 0 at each feed); from the disk it
 * counts its own ticks. 4 s and it returns into guard_rescue, which stops the audio and USB,
 * says "(RESCUE)" in the launcher's mailbox (so the launcher shows its menu, not the default
 * app again) and starts the loader, which starts the launcher. rescue_arm() (app_begin())
 * later takes the timer and ISTP over: an app must call app_begin() within 4 s. The
 * launcher itself (linked at 0xC3F00000) is guarded only over MIDI, as before.
 * The loader's entry is the flashed one's (loader/, _c_int00): rescue.h reads it
 * from flash, which needs more than start-up has, so the guard reads the entry that the
 * loader or launch_loader_entry() noted in DDR (launch.h, LAUNCH_ENTRY_REC). GUARD_LOADER is
 * only the fallback, the loader's link address: an entry noted since power-on always wins. */
#define GUARD_LOADER    0xC141B480u
#define GUARD_TICKS     (4u * 24000000u)    /* the watchdog counts at 24 MHz */
#define GUARD_OWN_TICKS 40u                 /* 4 s of the guard's own 100 ms ticks */
#define GUARD_LAUNCHER  0xC3F00000u         /* the launcher's origin (Makefile) */
#define WD_TIM12        0x01C21010u
#define WD_WDTCR        0x01C21028u
#define R32(a)          (*(volatile uint32_t *)(a))
#define LAUNCH_BOX_ONLY
#include "launch.h"

uint32_t guard_ticks;                       /* the disk guard's count (guard_isr_own) */
void _start_c(void);

static uint32_t guard_vecs[128] ALIGNED(1024);
void guard_isr(void);
__asm__(
    "        .text\n"
    "        .global guard_isr\n"
    "guard_isr:\n"
    "        addk    .s2     -16, b15\n"
    "        nop     1\n"
    "        stw     .d2t1   a0, *+b15(4)\n"
    "        stw     .d2t1   a1, *+b15(8)\n"
    "        stw     .d2t1   a2, *+b15(12)\n"
    "        stw     .d2t2   b0, *+b15(16)\n"
    "        mvkl    .s1     0x01C20044, a0\n"          /* Timer64P0 INTCTLSTAT: acknowledged */
    "        mvkh    .s1     0x01C20044, a0\n"
    "        mvk     .s1     3, a1\n"
    "        stw     .d1t1   a1, *a0\n"
    "        mvkl    .s1     0x01C21010, a0\n"          /* the watchdog's count since a feed */
    "        mvkh    .s1     0x01C21010, a0\n"
    "        ldw     .d1t1   *a0, a1\n"
    "        mvkl    .s1     96000000, a2\n"            /* GUARD_TICKS */
    "        mvkh    .s1     96000000, a2\n"
    "        nop     3\n"
    "        cmpgtu  .l1     a1, a2, a2\n"
    "        nop     1\n"
    "  [a2]  mvkl    .s2     guard_rescue, b0\n"
    "  [a2]  mvkh    .s2     guard_rescue, b0\n"
    "        nop     1\n"
    "  [a2]  mvc     .s2     b0, irp\n"
    "        ldw     .d2t1   *+b15(4), a0\n"
    "        ldw     .d2t1   *+b15(8), a1\n"
    "        ldw     .d2t1   *+b15(12), a2\n"
    "        ldw     .d2t2   *+b15(16), b0\n"
    "        nop     4\n"
    "        addk    .s2     16, b15\n"
    "        b       .s2     irp\n"
    "        nop     5\n");

/* The same, from the disk: its own count of ticks in place of the watchdog's counter. */
void guard_isr_own(void);
__asm__(
    "        .text\n"
    "        .global guard_isr_own\n"
    "guard_isr_own:\n"
    "        addk    .s2     -16, b15\n"
    "        nop     1\n"
    "        stw     .d2t1   a0, *+b15(4)\n"
    "        stw     .d2t1   a1, *+b15(8)\n"
    "        stw     .d2t1   a2, *+b15(12)\n"
    "        stw     .d2t2   b0, *+b15(16)\n"
    "        mvkl    .s1     0x01C20044, a0\n"          /* Timer64P0 INTCTLSTAT: acknowledged */
    "        mvkh    .s1     0x01C20044, a0\n"
    "        mvk     .s1     3, a1\n"
    "        stw     .d1t1   a1, *a0\n"
    "        mvkl    .s1     guard_ticks, a0\n"        /* one more tick */
    "        mvkh    .s1     guard_ticks, a0\n"
    "        ldw     .d1t1   *a0, a1\n"
    "        nop     4\n"
    "        addk    .s1     1, a1\n"
    "        stw     .d1t1   a1, *a0\n"
    "        mvk     .s1     40, a2\n"                 /* GUARD_OWN_TICKS */
    "        cmpgtu  .l1     a1, a2, a2\n"
    "        nop     1\n"
    "  [a2]  mvkl    .s2     guard_rescue, b0\n"
    "  [a2]  mvkh    .s2     guard_rescue, b0\n"
    "        nop     1\n"
    "  [a2]  mvc     .s2     b0, irp\n"
    "        ldw     .d2t1   *+b15(4), a0\n"
    "        ldw     .d2t1   *+b15(8), a1\n"
    "        ldw     .d2t1   *+b15(12), a2\n"
    "        ldw     .d2t2   *+b15(16), b0\n"
    "        nop     4\n"
    "        addk    .s2     16, b15\n"
    "        b       .s2     irp\n"
    "        nop     5\n");

__attribute__((used, noreturn)) void guard_rescue(void)
{
    uint32_t t0;
    CREG_SET(CSR, CSR & ~1u);
    CREG_SET(IER, 0);
    R32(RT_TCR) = 0;
    R32(RT_INTCTLSTAT) = RT_PRDINTSTAT12;
    R32(0x01C01028u) = 3;                   /* EDMA_EECR: the audio channels (0 and 1) */
    R32(0x01D00044u) = 0;                   /* McASP0 GBLCTL */
    *(volatile uint8_t *)0x01E00401u = 0;   /* USB POWER: soft disconnect */
    launch_write(LAUNCH_NONE, "(RESCUE)", 0);   /* the launcher: its menu, not this app again */
    for (t0 = TSCL; TSCL - t0 < 20u * 372000u; )
        ;
    R32(0x01845040u) = 1;                   /* L1DWB, L2WB: BOOT_STEP's word reaches DDR */
    while (R32(0x01845040u) & 1)
        ;
    R32(0x01845000u) = 1;
    while (R32(0x01845000u) & 1)
        ;
    {
        /* the flashed loader's entry as the launcher or loader noted it (launch.h): a new
         * loader build moves it; the constant only when nothing noted it since power-on */
        uint32_t e = launch_entry_noted();
        if (e < 0xC141B480u || e >= 0xC1800000u)
            e = GUARD_LOADER;
        ((void (*)(void))e)();
    }
    for (;;)
        ;
}

static void guard_arm(void)
{
    const unsigned midi = (R32(WD_WDTCR) & (1u << 14)) != 0;   /* the watchdog: started over MIDI */
    if (!midi && (uint32_t)_start_c >= GUARD_LAUNCHER)
        return;                             /* the launcher, from the loader: nothing to go back to */
    guard_ticks = 0;
    /* Fed once here, so the 4 s count from this start: after a soft restart (an app that
     * went 4 s unfed, then the loader) the count was past 4 s already, and the guard sent
     * the GCC launcher back to the loader at once, again and again, until the watchdog
     * switched the unit off. */
    if (midi) {
        R32(WD_WDTCR) = 0xA5C6u << 16 | 1u << 14;
        R32(WD_WDTCR) = 0xDA7Eu << 16 | 1u << 14;
    }
#ifdef GUARD_OWN_TEST                       /* a RAM-run (the watchdog on) testing the disk's guard */
    rescue_vectors_build(guard_vecs, (uint32_t)guard_isr_own);
#else
    rescue_vectors_build(guard_vecs, (uint32_t)(midi ? guard_isr : guard_isr_own));
#endif
    R32(0x01845044u) = 1;                   /* L1DWBINV, L2WBINV, L1PINV: new code in RAM */
    while (R32(0x01845044u) & 1)
        ;
    R32(0x01845004u) = 1;
    while (R32(0x01845004u) & 1)
        ;
    R32(0x01845028u) = 1;
    while (R32(0x01845028u) & 1)
        ;
    R32(RT_TCR) = 0;
    R32(RT_TGCR) = 0;
    R32(RT_TGCR) = 3;
    R32(RT_TIM12) = 0;
    R32(RT_TIM34) = 0;
    R32(RT_PRD12) = RESCUE_TICK_MS * 24000u;
    R32(RT_PRD34) = 0;
    R32(RT_INTCTLSTAT) = RT_PRDINTEN12 | RT_PRDINTSTAT12;
    R32(DSPINTC_INTMUX1) = (R32(DSPINTC_INTMUX1) & ~0x7Fu) | RESCUE_EVENT;
    CREG_SET(ISTP, (uint32_t)guard_vecs);
    CREG_SET(ICR, 1u << RESCUE_INT);
    R32(RT_TCR) = 2u << 6;
    CREG_SET(IER, IER | 1u << RESCUE_INT | 2u);
    CREG_SET(CSR, CSR | 1u);
}

void _start_c(void)
{
    char *p;
    void (**f)(void);
#ifndef GCC_LOADER                          /* (not the loader: it runs between a hang and the launcher) */
    if ((uint32_t)_start_c < GUARD_LAUNCHER)
        BOOT_STEP(50);
#endif                      /* an app's first step (the launcher keeps the last app's) */
    for (p = __bss_start; p < __bss_end; p++)
        *p = 0;
#ifndef GCC_LOADER                          /* the flashed loader (loader/): nothing to go back */
    guard_arm();                            /* to, and it waits on its error screens for good */
#endif
    for (f = __init_array_start; f < __init_array_end; f++)
        (*f)();
#ifndef GCC_LOADER                          /* (not the loader: it runs between a hang and the launcher) */
    if ((uint32_t)_start_c < GUARD_LAUNCHER)
        BOOT_STEP(51);
#endif
    main();
    for (;;)
        ;
}

/* malloc's ceiling: the top of the app's block, unless the app keeps memory above the heap for
 * itself (a module pool from __app_end up) and lowers it before any malloc. */
char *app_heap_end = __heap_end;

void *sbrk(ptrdiff_t n)
{
    static char *brk;
    char *old;
    if (!brk)
        brk = __heap_start;
    if (n < 0 || app_heap_end - brk < n) {
        errno = ENOMEM;
        return (void *)-1;
    }
    old = brk;
    brk += (n + 7) & ~7;
    return old;
}

struct stat;
int close(int fd) { (void)fd; errno = ENOSYS; return -1; }
int read(int fd, void *b, unsigned n) { (void)fd, (void)b, (void)n; errno = ENOSYS; return -1; }
int write(int fd, const void *b, unsigned n) { (void)fd, (void)b; return (int)n; }
long lseek(int fd, long off, int whence) { (void)fd, (void)off, (void)whence; errno = ENOSYS; return -1; }
int fstat(int fd, struct stat *st) { (void)fd, (void)st; errno = ENOSYS; return -1; }
int isatty(int fd) { (void)fd; return 0; }
int getpid(void) { return 1; }
int kill(int pid, int sig) { (void)pid, (void)sig; errno = ENOSYS; return -1; }
void _exit(int code)
{
    (void)code;
    for (;;)                                /* abort(): the watchdog or the soft restart ends it */
        ;
}
