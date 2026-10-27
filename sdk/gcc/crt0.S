/* SPDX-License-Identifier: MIT */
; The entry of an app built by GCC (sdk/gcc/app.ld): the loader, or the launcher, jumps to
; _c_int00 with the image in place. The stack pointer, AMR to linear addressing (as TI's
; boot does), B14 to the app's near data, then C: start.c clears .bss and calls main.

        .section .text.c_int00, "ax"
        .global _c_int00
_c_int00:
        mvkl    .s2     __stack_top - 8, b15
        mvkh    .s2     __stack_top - 8, b15
        mvk     .s2     0, b0
        mvc     .s2     b0, amr
        mvkl    .s2     __c6xabi_DSBT_BASE, b14
        mvkh    .s2     __c6xabi_DSBT_BASE, b14
        callp   .s2     _start_c, b3
1:      b       .s2     1b              ; never reached: start.c does not return
        nop     5

