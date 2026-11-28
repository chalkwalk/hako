; SPDX-License-Identifier: MIT
; The power keeper, for PRU0 (stock/main.c loads it): for the stock firmware's first seconds,
; set the power pins again and again, so its start-up dropping them (it relies on the power
; button still being held, as at a power-on) lasts microseconds, not seconds. Then it halts.
; Its data RAM, written before it starts: +0 the bits to set, +4 how many times, +8 SET_DATA45.
; Assemble: pru-as keeper.S -o keeper.o && pru-ld keeper.o -o keeper.elf
; (binutils --target=pru); the words go into keeper.h. Only PRUv1 instructions.
        .text
        .global _start
_start:
        ldi     r0, 0
        lbbo    &r2, r0, 0, 4
        lbbo    &r3, r0, 4, 4
        lbbo    &r1, r0, 8, 4
again:
        sbbo    &r2, r1, 0, 4
        ldi     r4, 1000                ; about 11 us at 186 MHz
wait:
        sub     r4, r4, 1
        qbne    wait, r4, 0
        sub     r3, r3, 1
        qbne    again, r3, 0
        halt
