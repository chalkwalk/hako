/* SPDX-License-Identifier: MIT */
/* Host test of FatFs on the internal disk (sdk/ffdisk.h drive "1:" over spiflash.h and
 * spiflash_wr.h), compiled with the vendored FatFs against the emulated SPI NOR flash.
 *
 *   ffdisk_test FLASH.img      (16 MB: the unit's layout, the USB disk at 0x800000)
 *
 * It mounts the disk, makes APPS/, writes a 50 000-byte file with a long name in it and a
 * short one in the root, reads both back, lists the root, and writes the image back for
 * tests/host/run.sh to check with fsck.fat and mtools. The emulated flash aborts on any
 * erase or program below 0x807000. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "emu_flash.h"

static uint32_t tscl;
static volatile uint32_t *emu_reg(uint32_t a)
{
    static uint32_t other;
    volatile uint32_t *r = emu_spi_reg(a);
    if (r)
        return r;
    other = 3;
    return &other;
}

#define REG32(a)        (*emu_reg(a))
#define TSCL            (tscl += 1000)
#define CYCLES_PER_MS   1000000u
static void delay_ms(unsigned ms) { (void)ms; }

static unsigned stalls;
#define FFDISK_STALL()  (stalls++)

#include "spiflash.h"
#include "spiflash_wr.h"
#include "ffdisk.h"

#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); exit(1); } } while (0)

static uint8_t pattern(unsigned i) { return (uint8_t)(i * 7 + i / 251); }

int main(int argc, char **argv)
{
    static uint8_t data[50000], back[50000];
    static FATFS fs;
    FIL f;
    DIR d;
    FILINFO fi;
    UINT n;
    FRESULT r;
    unsigned i, entries = 0;
    FILE *fp;

    CHECK(argc == 2, "usage: ffdisk_test FLASH.img");
    fp = fopen(argv[1], "rb");
    CHECK(fp && fread(flash, 1, FLASH_SIZE, fp) == FLASH_SIZE, "read %s", argv[1]);
    fclose(fp);
    spiflash_init();

    CHECK((r = f_mount(&fs, "1:", 1)) == FR_OK, "mount: %d", r);
    CHECK(fs.fs_type == FS_FAT16, "not FAT16: %d", fs.fs_type);
    r = f_mkdir("1:/APPS");
    CHECK(r == FR_OK || r == FR_EXIST, "mkdir: %d", r);

    for (i = 0; i < sizeof data; i++)
        data[i] = pattern(i);
    CHECK((r = f_open(&f, "1:/APPS/A long file name.bin", FA_CREATE_ALWAYS | FA_WRITE)) == FR_OK, "open: %d", r);
    CHECK((r = f_write(&f, data, sizeof data, &n)) == FR_OK && n == sizeof data, "write: %d %u", r, n);
    CHECK((r = f_close(&f)) == FR_OK, "close: %d", r);
    CHECK(!flash_blk_dirty, "the sector cache is still dirty after f_close");

    CHECK((r = f_open(&f, "1:/HELLO.TXT", FA_CREATE_ALWAYS | FA_WRITE)) == FR_OK, "open 2: %d", r);
    CHECK(f_write(&f, "hello from FatFs\n", 17, &n) == FR_OK && n == 17, "write 2");
    CHECK(f_close(&f) == FR_OK, "close 2");

    CHECK((r = f_open(&f, "1:/apps/a LONG file NAME.bin", FA_READ)) == FR_OK, "reopen (any case): %d", r);
    CHECK((r = f_read(&f, back, sizeof back, &n)) == FR_OK && n == sizeof back, "read: %d %u", r, n);
    CHECK(!memcmp(data, back, sizeof data), "read back differs");
    f_close(&f);

    CHECK(f_opendir(&d, "1:/") == FR_OK, "opendir");
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        printf("  %-24s %8lu%s\n", fi.fname, (unsigned long)fi.fsize, fi.fattrib & AM_DIR ? " <dir>" : "");
        entries++;
    }
    f_closedir(&d);
    CHECK(entries >= 2, "root has %u entries", entries);
    CHECK(f_unmount("1:") == FR_OK, "unmount");

    /* the guard: a write below 0x807000 must fail (FatFs never asks; ask directly) */
    CHECK(disk_write(1, data, 0, 1) == RES_WRPRT, "LBA 0 (the MBR) was not write protected");

    printf("PASS: FatFs on the internal disk: APPS/A long file name.bin 50000 bytes and HELLO.TXT"
           " read back; %lu erases, %u stalls\n", erases, stalls);
    fp = fopen(argv[1], "wb");
    CHECK(fp && fwrite(flash, 1, FLASH_SIZE, fp) == FLASH_SIZE, "write %s", argv[1]);
    fclose(fp);
    return 0;
}
