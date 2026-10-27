/* SPDX-License-Identifier: MIT */
/* GNU ld script for an app built by GCC, as APP.BIN for the loader (`hako pack`). The Makefile sets APP_ORIGIN and APP_LENGTH with
 * --defsym: 0xC1800000 / 39 MB for an app (up to the launcher), 0xC3F00000 / 1 MB for the
 * launcher (the top of DDR; the flashed loader takes it there since v0.1.3).
 *
 * One contiguous loaded block from APP_ORIGIN: code, far constants and data, then the
 * near data B14 addresses (from __c6xabi_DSBT_BASE, as GNU ld's own script: .got,
 * .neardata, .rodata, .bss), .far and the stack. .bss/.far are stored as zeros in APP.BIN
 * (nothing clears that DDR at boot) and start.c clears them again anyway. .noinit
 * (NOINIT in sdk/cc.h) is in no segment: not in APP.BIN, not zeroed, right after the stack,
 * then newlib's heap to the end: an app's memory is one block below the launcher, which a trip
 * to the menu leaves alone (until 2026-11-15 .noinit was at 0xC2000000-0xC2800000, and the
 * launcher's load at 0xC2400000 overwrote the top of a big app's). __app_end: the end of
 * .noinit, where the heap starts; an app may take memory above it for itself (a module pool's
 * module pool), lowering app_heap_end (start.c) to keep malloc below it. */

ENTRY(_c_int00)

MEMORY {
    DDR (rwx)   : ORIGIN = APP_ORIGIN, LENGTH = APP_LENGTH
}

PHDRS { image PT_LOAD; }

SECTIONS {
    .text : {
        KEEP(*(.text.c_int00))
        *(.text .text.*)
    } > DDR :image
    .const : ALIGN(8) {
        *(.const .const.* .switch .gnu.linkonce.r.*)
    } > DDR :image
    .init_array : ALIGN(4) {                /* run by crt0.S (C++ statics; C has none) */
        __init_array_start = .;
        KEEP(*(SORT(.init_array.*)))
        KEEP(*(.init_array))
        __init_array_end = .;
    } > DDR :image
    .fardata : ALIGN(8) {
        *(.fardata .fardata.* .data .data.* .gnu.linkonce.d.*)
    } > DDR :image
    . = ALIGN(8);
    __c6xabi_DSBT_BASE = .;                 /* B14 (crt0.S) */
    .got : { *(.got.plt) *(.igot.plt) *(.got) *(.igot) } > DDR :image
    .neardata : ALIGN(8) {
        *(.neardata .neardata.* .gnu.linkonce.s.*)
    } > DDR :image
    .rodata : ALIGN(8) {
        *(.rodata .rodata.*)
    } > DDR :image
    .bss : ALIGN(8) {
        __bss_start = .;
        *(.bss .bss.* .gnu.linkonce.sb.* COMMON)
    } > DDR :image
    .far : ALIGN(8) {
        *(.far .far.* .gnu.linkonce.b.*)
        . = ALIGN(8);
        __bss_end = .;
    } > DDR :image
    .c6xabi.exidx : {                       /* libgcc's unwinder (pulled in by abort) wants the bounds */
        __exidx_start = .;
        *(.c6xabi.exidx*)
        __exidx_end = .;
    } > DDR :image
    .stack : ALIGN(8) {
        __stack_bottom = .;
        . += 0x10000;
        __stack_top = .;
    } > DDR :image
    .noinit (NOLOAD) : ALIGN(128) {
        *(.noinit .noinit.*)
    } > DDR :NONE
    __app_end = .;
    __heap_start = ALIGN(8);                /* newlib's malloc (printf's %f): sbrk.c, to the end of DDR */
    __heap_end = ORIGIN(DDR) + LENGTH(DDR);

    /DISCARD/ : {
        *(.c6xabi.extab* .comment .note.*)
    }
}
