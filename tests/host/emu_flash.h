/* SPDX-License-Identifier: MIT */
/* The emulated SPI NOR flash and SPI0 for the host tests (fat_test.c, usb_test.c with
 * USB_MSC): 16 MB in flash[], NOR rules (program only clears bits, erase sets a 4 KB sector
 * to 0xFF, both need write enable), and an abort on any erase or program below 0x807000,
 * which the guard in spiflash_wr.h must make impossible. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FLASH_SIZE      0x1000000u
static uint8_t flash[FLASH_SIZE];

/* --- the emulated SPI NOR: one transaction from CS low to CS high --- */
static uint8_t cmd, sr_wel;
static unsigned nbytes;
static uint32_t addr;
static unsigned long erases, programs, cmd_count[256];
/* Busy (flashbg_test.c): an erase or program then keeps the status's busy bit for this many
 * status reads, and any other command meanwhile is a failure: the chip would ignore it. */
static unsigned busy_erase, busy_program, busy_left;

static uint8_t nor_byte(uint8_t out, int last)
{
    uint8_t in = 0xFF;
    if (nbytes == 0) {
        cmd = out;
        cmd_count[cmd]++;
        addr = 0;
        if (busy_left && cmd != 0x05) {
            fprintf(stderr, "FAIL: command %02x while busy\n", cmd);
            exit(2);
        }
    } else if ((cmd == 0x03 || cmd == 0x02 || cmd == 0x20) && nbytes <= 3)
        addr = addr << 8 | out;
    else if (cmd == 0x03)
        in = flash[addr++ % FLASH_SIZE];
    else if (cmd == 0x05)
        in = sr_wel << 1 | 0x0C | (busy_left ? (busy_left--, 1) : 0);   /* BP0, BP1 as on the unit */
    else if (cmd == 0x9F)
        in = (uint8_t[]){ 0x9D, 0x60, 0x18 }[(nbytes - 1) % 3];
    else if (cmd == 0x02) {
        if (!sr_wel || addr < 0x807000) {
            fprintf(stderr, "FAIL: program at %06x (WEL %d)\n", addr, sr_wel);
            exit(2);
        }
        flash[addr] &= out;                 /* NOR: bits only go 1 -> 0 */
        addr = (addr & ~0xFFu) | ((addr + 1) & 0xFF);   /* wraps within the page */
    }
    nbytes++;
    if (last) {
        if (cmd == 0x06)
            sr_wel = 1;
        else if (cmd == 0x20) {
            if (!sr_wel || addr < 0x807000 || addr % 4096) {
                fprintf(stderr, "FAIL: erase at %06x (WEL %d)\n", addr, sr_wel);
                exit(2);
            }
            memset(flash + addr, 0xFF, 4096);
            erases++;
            sr_wel = 0, busy_left = busy_erase;
        } else if (cmd == 0x02) {
            programs++;
            sr_wel = 0, busy_left = busy_program;
        } else if (cmd != 0x05 && cmd != 0x03 && cmd != 0x9F) {
            fprintf(stderr, "FAIL: unexpected command %02x\n", cmd);
            exit(2);
        }
        nbytes = 0;
    }
    return in;
}

/* --- SPI0 registers: a write to SPIDAT1 shifts a byte; SPIBUF gives the bytes back in order
 * (RXEMPTY when none). The written value is known only after the access, so it is shifted at
 * the next SPI access; spiflash_read keeps one byte ahead, which needs the small queue. --- */
static uint32_t regs[0x1000], dat1_pending, rxq[4];
static unsigned rxn;

/* SPI0's registers, or 0 for any other address */
static volatile uint32_t *emu_spi_reg(uint32_t a)
{
    if (a < 0x01C41000 || a >= 0x01C42000)
        return 0;
    if (dat1_pending) {
        uint32_t d = regs[0x03C / 4];
        dat1_pending = 0;
        if (rxn == 4) {
            fprintf(stderr, "FAIL: SPI receive overrun\n");
            exit(2);
        }
        rxq[rxn++] = nor_byte(d & 0xFF, !(d & 1u << 28));
    }
    if (a == 0x01C4103C)                    /* SPIDAT1: every access is a write */
        dat1_pending = 1;
    else if (a == 0x01C41010)               /* SPIFLG: the transmitter always free */
        regs[0x010 / 4] = 1u << 9;
    else if (a == 0x01C41040) {             /* SPIBUF */
        if (rxn) {
            regs[0x040 / 4] = rxq[0];
            memmove(rxq, rxq + 1, --rxn * sizeof rxq[0]);
        } else
            regs[0x040 / 4] = 1u << 31;
    }
    return &regs[(a - 0x01C41000) / 4];
}
