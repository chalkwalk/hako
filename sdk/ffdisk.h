/* SPDX-License-Identifier: MIT */
/* FatFs (sdk/ext/fatfs, BSD-1-clause style; LIBS_<app> += fatfs) on the unit's disks:
 *
 *   "0:"  a USB stick through usbhost.h (include it first), FAT12/16/32 or exFAT
 *   "1:"  the internal 8 MB USB disk (flash 0x800000, FAT16), through spiflash.h and
 *         spiflash_wr.h (include them first): reads straight from the flash, writes through
 *         the sector cache, so nothing below 0x807000 can be written
 *
 * Long file names and subdirectories work on both (fat.h only reads the internal root).
 * Writing the internal disk: not while a computer has it mounted (usbmsc.h, msc.mounted),
 * and f_sync()/f_close() before anything else reads the flash directly (they flush the
 * sector cache). A flash erase stalls 50 ms: FFDISK_STALL() runs first (audio_silence). */

#include "ff.h"
#include "diskio.h"

#ifndef FFDISK_STALL
#define FFDISK_STALL()
#endif

#define FFDISK_INTERNAL     0x800000u       /* flash address of the internal disk's LBA 0 */
#define FFDISK_INTERNAL_N   16384u          /* its 512-byte blocks */

DSTATUS disk_status(BYTE pdrv)
{
#ifdef USBH_OTG_ID
    if (pdrv == 0)
        return usbh.msc_addr && tuh_msc_mounted(usbh.msc_addr) ? 0 : STA_NODISK;
#endif
#ifdef FLASH_WR_LOW
    if (pdrv == 1)
        return 0;
#endif
    return STA_NOINIT;
}

DSTATUS disk_initialize(BYTE pdrv)
{
    return disk_status(pdrv);
}

#ifdef FLASH_WR_LOW
/* An internal block, through the write cache if it holds that sector. */
static int ffdisk_internal_read(BYTE *buf, LBA_t lba)
{
    uint32_t a = FFDISK_INTERNAL + lba * 512;
    if (flash_blk_dirty && (a & ~(FLASH_SECTOR - 1)) == flash_blk_addr) {
        memcpy(buf, flash_blk + (a & (FLASH_SECTOR - 1)), 512);
        return 1;
    }
    return spiflash_read(a, buf, 512);
}
#endif

DRESULT disk_read(BYTE pdrv, BYTE *buf, LBA_t lba, UINT count)
{
#ifdef USBH_OTG_ID
    if (pdrv == 0)
        return usbh_msc_read(buf, lba, count) ? RES_OK : RES_ERROR;
#endif
#ifdef FLASH_WR_LOW
    if (pdrv == 1) {
        if (lba + count > FFDISK_INTERNAL_N)
            return RES_PARERR;
        for (; count; count--, lba++, buf += 512)
            if (!ffdisk_internal_read(buf, lba))
                return RES_ERROR;
        return RES_OK;
    }
#endif
    return RES_NOTRDY;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buf, LBA_t lba, UINT count)
{
#ifdef USBH_OTG_ID
    if (pdrv == 0)
        return usbh_msc_write(buf, lba, count) ? RES_OK : RES_ERROR;
#endif
#ifdef FLASH_WR_LOW
    if (pdrv == 1) {
        if (lba + count > FFDISK_INTERNAL_N)
            return RES_PARERR;
        for (; count; count--, lba++, buf += 512) {
            uint32_t a = FFDISK_INTERNAL + lba * 512;
            if (flash_blk_dirty && (a & ~(FLASH_SECTOR - 1)) != flash_blk_addr)
                FFDISK_STALL();             /* the cached sector is written out first */
            if (!flash_cache_write(a, buf, 512))
                return RES_WRPRT;
        }
        return RES_OK;
    }
#endif
    return RES_NOTRDY;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buf)
{
    switch (cmd) {
    case CTRL_SYNC:
#ifdef USBH_OTG_ID
        if (pdrv == 0)                      /* the stick's cache too (usbhost.h) */
            return usbh_msc_sync() ? RES_OK : RES_ERROR;
#endif
#ifdef FLASH_WR_LOW
        if (pdrv == 1) {
            if (flash_blk_dirty)
                FFDISK_STALL();
            return flash_cache_flush() ? RES_OK : RES_ERROR;
        }
#endif
        return RES_OK;
    case GET_SECTOR_COUNT:
#ifdef USBH_OTG_ID
        if (pdrv == 0) {
            *(LBA_t *)buf = usbh.msc_blocks;
            return RES_OK;
        }
#endif
        *(LBA_t *)buf = FFDISK_INTERNAL_N;
        return RES_OK;
    case GET_SECTOR_SIZE:
        *(WORD *)buf = 512;
        return RES_OK;
    case GET_BLOCK_SIZE:
        *(DWORD *)buf = pdrv == 1 ? 8 : 1;  /* the flash erases 4 KB */
        return RES_OK;
    }
    return RES_PARERR;
}
