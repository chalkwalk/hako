/* SPDX-License-Identifier: MIT */
/* Writing the SPI flash, for the USB disk only. Include after spiflash.h.
 *
 * GUARDED ON PURPOSE: erase and program refuse any address below FLASH_WR_LOW (0x807000),
 * so BOOT, PRESET, SYSTEM, the user regions and the disk's MBR can never be reached; the
 * check is in the two functions that send the commands. The status register is never
 * written (no 0x01): its block protection (BP0, BP1 on the unit: 256 KB, presumably BOOT
 * [guess]) stays as it is. Every changed 4 KB sector is read back and compared.
 *
 * Commands (standard SPI NOR, ISSI IS25LP128 class): 0x06 write enable, 0x20 4 KB sector
 * erase, 0x02 page program (256 bytes), status bit 0 = busy, bit 1 = write enabled. */

#include "watchdog.h"                      /* wd_kick() while waiting */

#define FLASH_WR_LOW    0x807000u           /* the 4 KB sector holding the partition start */
#define FLASH_WR_HIGH   0x1000000u
#define FLASH_SECTOR    4096u
#define FLASH_PAGE      256u

static int flash_wait_idle(unsigned ms)
{
    unsigned t0 = TSCL;
    for (;;) {
        int sr = spiflash_status();
        wd_kick();                          /* an erase can take a while */
        if (sr >= 0 && !(sr & 1))
            return 1;
        if (TSCL - t0 > ms * CYCLES_PER_MS)
            return 0;
    }
}

static int flash_write_enable(void)
{
    int sr;
    if (spiflash_inflight)
        spiflash_settle();
    if (spi_byte(0x06, 0) < 0)
        return 0;
    sr = spiflash_status();
    return sr >= 0 && sr & 2;
}

/* A write that waits (these, flash_update_sector) first lets flashbg.h finish (0: unset). */
static void (*flash_wr_first)(void);

static int flash_erase_sector(uint32_t addr)
{
    if (flash_wr_first)
        flash_wr_first();
    if (addr < FLASH_WR_LOW || addr >= FLASH_WR_HIGH || addr % FLASH_SECTOR)
        return 0;                           /* the guard */
    if (!flash_write_enable())
        return 0;
    if (spi_byte(0x20, 1) < 0 || spi_byte(addr >> 16, 1) < 0 || spi_byte(addr >> 8, 1) < 0
            || spi_byte(addr, 0) < 0)
        return 0;
    return flash_wait_idle(1000);           /* typically 50 ms, at most 300 */
}

/* Program up to one page (it must not cross a page boundary). */
static int flash_program(uint32_t addr, const uint8_t *p, unsigned n)
{
    if (flash_wr_first)
        flash_wr_first();
    unsigned i;
    if (addr < FLASH_WR_LOW || addr + n > FLASH_WR_HIGH || n == 0
            || addr / FLASH_PAGE != (addr + n - 1) / FLASH_PAGE)
        return 0;                           /* the guard */
    if (!flash_write_enable())
        return 0;
    if (spi_byte(0x02, 1) < 0 || spi_byte(addr >> 16, 1) < 0 || spi_byte(addr >> 8, 1) < 0
            || spi_byte(addr, 1) < 0)
        return 0;
    for (i = 0; i < n; i++)
        if (spi_byte(p[i], i + 1 < n) < 0)
            return 0;
    return flash_wait_idle(10);             /* typically 0.2 ms */
}

static unsigned flash_erases, flash_programs;   /* for the apps to show */

/* Make the 4 KB sector at addr hold data: nothing if it already does, programming alone if
 * only 1 -> 0 bit changes are needed, else erase and program. Then compare. 1 on success. */
static int flash_update_sector(uint32_t addr, const uint8_t *data)
{
    static uint8_t page[FLASH_PAGE];
    unsigned off, i, erase = 0, differ = 0;
    if (flash_wr_first)                     /* (before reading: what it reads is then whole) */
        flash_wr_first();
    for (off = 0; off < FLASH_SECTOR; off += FLASH_PAGE) {
        if (!spiflash_read(addr + off, page, FLASH_PAGE))
            return 0;
        for (i = 0; i < FLASH_PAGE; i++) {
            differ |= page[i] != data[off + i];
            erase |= (page[i] & data[off + i]) != data[off + i];
        }
    }
    if (!differ)
        return 1;
    if (erase) {
        if (!flash_erase_sector(addr))
            return 0;
        flash_erases++;
    }
    for (off = 0; off < FLASH_SECTOR; off += FLASH_PAGE) {
        int blank = 1;
        for (i = 0; i < FLASH_PAGE && blank; i++)
            blank = data[off + i] == 0xFF;
        if (blank)
            continue;                       /* erased already reads 0xFF */
        if (!flash_program(addr + off, data + off, FLASH_PAGE))
            return 0;
        flash_programs++;
    }
    for (off = 0; off < FLASH_SECTOR; off += FLASH_PAGE) {
        if (!spiflash_read(addr + off, page, FLASH_PAGE))
            return 0;
        for (i = 0; i < FLASH_PAGE; i++)
            if (page[i] != data[off + i])
                return 0;
    }
    return 1;
}

/* A write-back cache of one 4 KB sector, so that sequential 512-byte writes cost one erase
 * per sector. flash_cache_flush() must be called at the end. */
static uint8_t flash_blk[FLASH_SECTOR];
static uint32_t flash_blk_addr = ~0u;
static int flash_blk_dirty;

static int flash_cache_flush(void)
{
    int ok = 1;
    if (flash_blk_dirty)
        ok = flash_update_sector(flash_blk_addr, flash_blk);
    flash_blk_dirty = 0;
    return ok;
}

static int flash_cache_write(uint32_t addr, const uint8_t *p, unsigned n)
{
    if (flash_wr_first)                     /* (its sector is read whole first) */
        flash_wr_first();
    while (n) {
        uint32_t base = addr & ~(FLASH_SECTOR - 1), off = addr - base;
        unsigned k = FLASH_SECTOR - off < n ? FLASH_SECTOR - off : n, i;
        if (base < FLASH_WR_LOW || base >= FLASH_WR_HIGH)
            return 0;
        if (base != flash_blk_addr) {
            if (!flash_cache_flush())
                return 0;
            if (!spiflash_read(base, flash_blk, FLASH_SECTOR))
                return 0;
            flash_blk_addr = base;
        }
        for (i = 0; i < k; i++)
            flash_blk[off + i] = p[i];
        flash_blk_dirty = 1;
        addr += k;
        p += k;
        n -= k;
    }
    return 1;
}
