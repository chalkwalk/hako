/* SPDX-License-Identifier: MIT */
/* Host test of the flash and FAT code the apps use (spiflash.h, fat.h,
 * spiflash_wr.h, fatw.h), compiled unchanged against an emulated SPI0 and SPI NOR flash.
 *
 *   fat_test FLASH.img      (16 MB: the unit's layout, the USB disk at 0x800000)
 *
 * It runs hello_disk's sequence (RUNS.TXT count, TEST.TXT written and read back, RUNS.TXT
 * replaced) and writes the image back. The emulated flash keeps NOR rules (program only
 * clears bits, erase sets a 4 KB sector to 0xFF, both need write enable) and aborts on any
 * erase or program below 0x807000, which the guard must make impossible. tests/host/run.sh
 * builds an image with mkfs.fat and checks the result with fsck.fat and mtools. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "emu_flash.h"

static uint32_t tscl;
static volatile uint32_t *emu_reg(uint32_t a)
{
    static uint32_t other;                  /* PSC and the rest: read back as "on" */
    volatile uint32_t *r = emu_spi_reg(a);
    if (r)
        return r;
    other = 3;
    return &other;
}

#define REG32(a)        (*emu_reg(a))
#define TSCL            (tscl += 1000)      /* 1 ms per read: timeouts still end */
#define CYCLES_PER_MS   1000000u
static void delay_ms(unsigned ms) { (void)ms; }

#include "spiflash.h"
#include "fat.h"
#include "spiflash_wr.h"
#include "fatw.h"

static unsigned test_line(unsigned i, uint8_t *p)
{
    return sprintf((char *)p, "line %04u: the quick brown fox jumps over the lazy dog\n", i);
}

#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); exit(1); } } while (0)

int main(int argc, char **argv)
{
    static uint8_t buf[1024];
    struct fatw_file w;
    struct fat_file f;
    const char *err;
    uint8_t line[64];
    uint32_t runs = 0, total = 0, pos = 0;
    unsigned i, n = 0, k = 0;
    int r;
    FILE *fp;

    CHECK(argc == 2, "usage: fat_test FLASH.img");
    fp = fopen(argv[1], "rb");
    CHECK(fp && fread(flash, 1, FLASH_SIZE, fp) == FLASH_SIZE, "read %s", argv[1]);
    fclose(fp);

    spiflash_init();
    CHECK(spiflash_id() == 0x9D6018, "ID");
    err = fat_mount();
    CHECK(!err, "mount: %s", err);
    printf("FAT%d lba %u spc %u reserved %u fat %u root %u clusters %u\n", fat.fat16 ? 16 : 12,
           fat.lba, fat.spc, fat.reserved, fat.fat_size, fat.root_entries, fat.clusters);
    /* one folder down (an app's own folder, launch.h): the last of 41 entries is past its first cluster */
    CHECK(fat_open("SYNTH/SYNTH.APP", &f) && f.size == 13 && fat_read(&f, buf, 512) == 13
          && !memcmp(buf, "the app file\n", 13), "SYNTH/SYNTH.APP");
    CHECK(fat_open("SYNTH/F49.TXT", &f) && fat_read(&f, buf, 512) == 8 && !memcmp(buf, "file 49\n", 8), "SYNTH/F49.TXT");
    CHECK(!fat_open("SYNTH.APP", &f) && !fat_open("SYNTH/NONE.APP", &f) && !fat_open("NONE/SYNTH.APP", &f)
          && !fat_open("SYNTH", &f), "found what is not there");
    err = fatw_begin();
    CHECK(!err, "fatw_begin: %s", err);

    /* the guard, called directly */
    CHECK(!flash_erase_sector(0x806000) && !flash_erase_sector(0x000000) && !flash_erase_sector(0x100000),
          "erase below 0x807000 was not refused");
    CHECK(!flash_program(0x800000, buf, 16), "program below 0x807000 was not refused");

    if (fat_open("RUNS.TXT", &f) && (r = fat_read(&f, buf, sizeof buf)) > 0)
        for (i = 0; i < (unsigned)r && buf[i] >= '0' && buf[i] <= '9'; i++)
            runs = 10 * runs + buf[i] - '0';
    runs++;

    CHECK(fatw_create("TEST.TXT", &w), "create");
    for (i = 0; i < 200; i++) {
        n = test_line(i, line);
        CHECK(fatw_write(&w, line, n), "write");
        total += n;
    }
    CHECK(fatw_close(&w), "close");

    CHECK(fat_open("TEST.TXT", &f) && f.size == total, "reopen");
    i = 0;
    n = k = 0;
    while ((r = fat_read(&f, buf, sizeof buf)) > 0)
        for (int j = 0; j < r; j++, pos++) {
            if (k == n) {
                n = test_line(i++, line);
                k = 0;
            }
            CHECK(buf[j] == line[k++], "mismatch at %u", pos);
        }
    CHECK(r == 0 && pos == total, "read back");

    n = sprintf((char *)line, "%u\n", runs);
    CHECK(fatw_create("RUNS.TXT", &w) && fatw_write(&w, line, n) && fatw_close(&w), "RUNS.TXT");

    printf("run %u: TEST.TXT %u bytes; %lu erases, %lu page programs, %lu reads\n", runs, total,
           erases, programs, cmd_count[0x03]);
    fp = fopen(argv[1], "wb");
    CHECK(fp && fwrite(flash, 1, FLASH_SIZE, fp) == FLASH_SIZE, "write %s", argv[1]);
    fclose(fp);
    return 0;
}
