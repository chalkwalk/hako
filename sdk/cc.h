/* SPDX-License-Identifier: MIT */
/* What differs between the compilers that build the SDK:
 *
 *   GCC, tic6x-elf       the unit: control registers through MVC, attributes
 *   the computer's gcc   the host tests: no control registers; the attributes only
 *
 * Control registers read as their names (TSCL, CSR, IER, IFR, ISTP, IRP, NRP, ...); write
 * them with CREG_SET(CSR, CSR & ~1u). NOINIT puts a big buffer in .noinit (not stored in APP.BIN, not
 * zeroed: the app fills it), ALIGNED(n) aligns a variable. */

#ifndef HAKO_CC_H
#define HAKO_CC_H

#include <stdint.h>

#if defined(__TMS320C6X__)

#include <c6x_intrinsics.h>                 /* _sadd, _lmbd, ... */

/* MVC moves to and from a control register through a B register (.S2) */
#define CREG_RW_(name, reg)                                                         \
    static inline uint32_t creg_r_##name(void)                                      \
    { uint32_t v; __asm__ volatile ("mvc .s2 " reg ", %0" : "=b"(v)); return v; }   \
    static inline void creg_w_##name(uint32_t v)                                    \
    { __asm__ volatile ("mvc .s2 %0, " reg : : "b"(v) : "memory"); }
CREG_RW_(AMR, "amr")
CREG_RW_(CSR, "csr")
CREG_RW_(IFR, "ifr")
CREG_RW_(ICR, "icr")
CREG_RW_(IER, "ier")
CREG_RW_(ISTP, "istp")
CREG_RW_(IRP, "irp")
CREG_RW_(NRP, "nrp")
CREG_RW_(TSCL, "tscl")
CREG_RW_(TSCH, "tsch")
CREG_RW_(ILC, "ilc")
CREG_RW_(RILC, "rilc")
#undef CREG_RW_
#define AMR             creg_r_AMR()
#define CSR             creg_r_CSR()
#define IFR             creg_r_IFR()
#define IER             creg_r_IER()
#define ISTP            creg_r_ISTP()
#define IRP             creg_r_IRP()
#define NRP             creg_r_NRP()
#define TSCL            creg_r_TSCL()
#define TSCH            creg_r_TSCH()
#define ILC             creg_r_ILC()
#define RILC            creg_r_RILC()
#define CREG_SET(r, v)  creg_w_##r(v)       /* r is pasted, so not expanded: CSR stays CSR */
#define NOINIT          __attribute__((section(".noinit")))
#define ALIGNED(n)      __attribute__((aligned(n)))
#define CC_GCC          1

#else                                       /* the computer: the host tests */

#define NOINIT
#define ALIGNED(n)      __attribute__((aligned(n)))
#define CC_HOST         1

#endif

#ifndef CC_HOST
/* Start-up breadcrumbs: BOOT_STEP(n) leaves n in a word of the launcher's mailbox page
 * (sdk/launch.h; nothing else uses it); the soft restarts write the caches back, so it
 * outlasts one: after it, `hako peek 0xC17FF200` (under any LAB app) says how far it got. */
#define BOOT_STEP_ADDR  0xC17FF200u
#define BOOT_STEP(n)    (*(volatile uint32_t *)BOOT_STEP_ADDR = (n))
#define BOOT_PC_ADDR    0xC17FF204u         /* where the soft restart found the app (rescue.h): its code address */
#endif
#endif
