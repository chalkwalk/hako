/* SPDX-License-Identifier: MIT */
/* Writing 512-byte blocks of the USB disk a step at a time, between audio blocks, so nothing
 * stops to wait for the flash. The blocks may lie anywhere (a file's, wherever the file system
 * put them): each 4 KB flash sector they touch is read, merged, erased, programmed and read
 * back, one step a call. An erase runs in the flash chip by itself (typically 50 ms, at most
 * 300); a page (256 bytes) sent or read costs about 0.25 ms of CPU. While a sector is being
 * rewritten it reads as it will be (spiflash_overlay); a write that waits for the flash
 * (spiflash_wr.h) first lets this finish (flash_wr_first), so the two never hold different
 * copies of one sector.
 *
 *   flashbg_start(addr, data, n)   n blocks: addr[i] the flash address of block i (512-aligned,
 *                                  inside the USB disk), data its 512 bytes, each in turn;
 *                                  data must stay as it is until done. 0: refused (busy)
 *   flashbg_step()                 1 while there is more to do, 0 done, -1 failed
 *   flashbg_finish()               the rest now (the flash's time, not the audio's)
 *
 * The caller writes only blocks a file of its own holds. Include after spiflash_wr.h. */
#ifndef FLASHBG_H
#define FLASHBG_H

#define FLASHBG_MAX     64                  /* blocks a job */

static struct {
    uint32_t addr[FLASHBG_MAX];             /* sorted */
    const uint8_t *data[FLASHBG_MAX];
    unsigned n, i, j;                       /* blocks; the first of this sector's, the next sector's */
    uint32_t sector;                        /* the one being rewritten */
    unsigned phase, page, merged;           /* phase: 0 idle, 1 read, 2 erase, 3 program, 4 compare */
    int result;
    uint8_t buf[FLASH_SECTOR];              /* the sector as it will be */
} fbg;

/* The sector being rewritten, as it will be: from the merge until it reads back right. */
static int flashbg_overlay(uint32_t addr, uint8_t *dst, unsigned n)
{
    if (!fbg.phase || !fbg.merged || addr < fbg.sector || addr + n > fbg.sector + FLASH_SECTOR)
        return 0;
    memcpy(dst, fbg.buf + (addr - fbg.sector), n);
    return 1;
}

static int flashbg_finish(void);
static void flashbg_first(void) { if (fbg.phase) flashbg_finish(); }

static void flashbg_sector(void)            /* the next sector's blocks: i .. j - 1 */
{
    fbg.i = fbg.j;
    fbg.sector = fbg.addr[fbg.i] & ~(FLASH_SECTOR - 1);
    for (fbg.j = fbg.i; fbg.j < fbg.n && (fbg.addr[fbg.j] & ~(FLASH_SECTOR - 1)) == fbg.sector; fbg.j++)
        ;
    fbg.phase = 1, fbg.page = 0, fbg.merged = 0;
}

static int flashbg_start(const uint32_t *addr, const uint8_t *data, unsigned n)
{
    unsigned i, k;
    if (fbg.phase || !n || n > FLASHBG_MAX)
        return 0;
    for (i = 0; i < n; i++)
        if (addr[i] < FLASH_WR_LOW || addr[i] + 512 > FLASH_WR_HIGH || addr[i] % 512)
            return 0;
    if (!flash_cache_flush())               /* (the cache may hold one of these sectors) */
        return 0;
    flash_blk_addr = ~0u;
    for (i = 0; i < n; i++) {               /* in address order: a sector's blocks together */
        for (k = i; k > 0 && fbg.addr[k - 1] > addr[i]; k--)
            fbg.addr[k] = fbg.addr[k - 1], fbg.data[k] = fbg.data[k - 1];
        fbg.addr[k] = addr[i], fbg.data[k] = data + 512 * i;
    }
    fbg.n = n, fbg.j = 0, fbg.result = 1;
    spiflash_overlay = flashbg_overlay, flash_wr_first = flashbg_first;
    flashbg_sector();
    return 1;
}

/* A step failed (the SPI timed out, or it didn't read back right): once erased, the sector's
 * other files are only in buf; it is written the waiting way, once, before giving up. */
static int flashbg_fail(void)
{
    unsigned erased = fbg.phase >= 3 || (fbg.phase == 2 && spiflash_inflight);
    fbg.phase = 0, fbg.merged = 0, fbg.result = -1;
    if (erased)
        flash_update_sector(fbg.sector, fbg.buf);
    return -1;
}

static int flashbg_step(void)
{
    uint32_t a;
    unsigned k;
    if (!fbg.phase)
        return fbg.result > 0 ? 0 : fbg.result;
    if (spiflash_inflight) {                /* the last step still running: nothing yet */
        int sr = spiflash_status();
        if (sr < 0 || sr & 1)
            return 1;
        spiflash_inflight = 0;
    }
    a = fbg.sector + fbg.page * FLASH_PAGE;
    switch (fbg.phase) {
    case 1:                                 /* read it, a page a step */
        if (!spiflash_read(a, fbg.buf + fbg.page * FLASH_PAGE, FLASH_PAGE))
            return flashbg_fail();
        if (++fbg.page < FLASH_SECTOR / FLASH_PAGE)
            return 1;
        {                                   /* then ours into it: no change, no writing */
            unsigned differ = 0;
            for (k = fbg.i; k < fbg.j; k++) {
                uint8_t *d = fbg.buf + (fbg.addr[k] - fbg.sector);
                differ |= memcmp(d, fbg.data[k], 512) != 0;
                memcpy(d, fbg.data[k], 512);
            }
            fbg.merged = 1, fbg.page = 0;
            if (!differ) {
                fbg.merged = 0;
                if (fbg.j == fbg.n)
                    fbg.phase = 0;
                else
                    flashbg_sector();
                return fbg.phase ? 1 : 0;
            }
            fbg.phase = 2;
        }
        return 1;
    case 2:                                 /* erase it */
        if (!flash_write_enable() || spi_byte(0x20, 1) < 0 || spi_byte(a >> 16, 1) < 0
                || spi_byte(a >> 8, 1) < 0 || spi_byte(a, 0) < 0)
            return flashbg_fail();
        flash_erases++;
        spiflash_inflight = 1, fbg.phase = 3;
        return 1;
    case 3:                                 /* its pages, the blank ones left as erased */
        for (; fbg.page < FLASH_SECTOR / FLASH_PAGE; fbg.page++) {
            const uint8_t *p = fbg.buf + fbg.page * FLASH_PAGE;
            for (k = 0; k < FLASH_PAGE && p[k] == 0xFF; k++)
                ;
            if (k < FLASH_PAGE)
                break;
        }
        if (fbg.page == FLASH_SECTOR / FLASH_PAGE) {
            fbg.phase = 4, fbg.page = 0;
            return 1;
        }
        a = fbg.sector + fbg.page * FLASH_PAGE;
        if (!flash_write_enable() || spi_byte(0x02, 1) < 0 || spi_byte(a >> 16, 1) < 0
                || spi_byte(a >> 8, 1) < 0 || spi_byte(a, 1) < 0)
            return flashbg_fail();
        for (k = 0; k < FLASH_PAGE; k++)
            if (spi_byte(fbg.buf[fbg.page * FLASH_PAGE + k], k + 1 < FLASH_PAGE) < 0)
                return flashbg_fail();
        flash_programs++;
        spiflash_inflight = 1, fbg.page++;
        return 1;
    default: {                              /* 4: read back, a page a step */
        static uint8_t got[FLASH_PAGE];
        fbg.merged = 0;                     /* (the flash itself, now) */
        k = spiflash_read(a, got, FLASH_PAGE) && !memcmp(got, fbg.buf + fbg.page * FLASH_PAGE, FLASH_PAGE);
        fbg.merged = 1;
        if (!k)
            return flashbg_fail();
        if (++fbg.page < FLASH_SECTOR / FLASH_PAGE)
            return 1;
        fbg.merged = 0;
        if (fbg.j == fbg.n) {
            fbg.phase = 0;
            return 0;
        }
        flashbg_sector();
        return 1;
    }
    }
}

static int flashbg_finish(void)
{
    int r;
    while ((r = flashbg_step()) > 0)
        wd_kick();
    return r;
}

/* The next step starts an erase (the flash then busy for 50 ms or more): a caller about to
 * read can hold off on it. The sector meanwhile reads as it will be. */
static int flashbg_erase_next(void) { return fbg.phase == 2 && !spiflash_inflight; }

#endif
