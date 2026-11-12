/* SPDX-License-Identifier: MIT */
/* Host test of sdk/flashbg.h, the background writer, on the emulated SPI NOR (emu_flash.h)
 * with a busy chip (any command but status while busy fails), under FatFs as an app that records uses it:
 *
 *   flashbg_test FLASH.img     (the image ffdisk_test left: a FAT disk at 0x800000)
 *
 * A 16 KB file is written block by block alternately with another file, so their blocks share
 * flash sectors. Then the first file's blocks are rewritten in the background, a step at a
 * time: meanwhile the other file reads right (the overlay), a write to it finishes the job
 * first (flash_wr_first), and at the end both files hold what they should. The image is
 * written back for run.sh's fsck. */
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

#include "spiflash.h"
#include "spiflash_wr.h"
#include "flashbg.h"
#include "ffdisk.h"

#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); exit(1); } } while (0)

#define RN      (16 * 1024)
#define ON      (16 * 1024)

static uint8_t want_r[RN], want_o[ON], got[RN > ON ? RN : ON];

static void file_is(const char *path, const uint8_t *want, unsigned n, const char *when)
{
    FIL f;
    UINT k = 0;
    CHECK(f_open(&f, path, FA_READ) == FR_OK && f_read(&f, got, n, &k) == FR_OK && k == n, "%s: %s not read", when, path);
    f_close(&f);
    CHECK(!memcmp(got, want, n), "%s: %s differs", when, path);
}

int main(int argc, char **argv)
{
    static FATFS fs;
    static uint8_t img[RN];
    static uint32_t blk[RN / 512];
    FIL fr, fo;
    UINT k;
    unsigned i, shared = 0, steps = 0, reads = 0;
    FILE *fp;
    int r;

    CHECK(argc == 2, "usage: flashbg_test FLASH.img");
    fp = fopen(argv[1], "rb");
    CHECK(fp && fread(flash, 1, FLASH_SIZE, fp) == FLASH_SIZE, "read %s", argv[1]);
    fclose(fp);
    spiflash_init();
    CHECK(f_mount(&fs, "1:", 1) == FR_OK, "mount");

    /* the two files, 1 KB of each in turn: their blocks share sectors */
    for (i = 0; i < RN; i++)
        want_r[i] = (uint8_t)(i * 13 + 1), want_o[i % ON] = (uint8_t)(i * 5 + 7);
    CHECK(f_open(&fr, "1:/REC.BIN", FA_CREATE_ALWAYS | FA_WRITE) == FR_OK, "open REC");
    CHECK(f_open(&fo, "1:/OTHER.BIN", FA_CREATE_ALWAYS | FA_WRITE) == FR_OK, "open OTHER");
    for (i = 0; i < RN; i += 1024) {
        CHECK(f_write(&fr, want_r + i, 1024, &k) == FR_OK && k == 1024, "write REC");
        CHECK(f_write(&fo, want_o + i, 1024, &k) == FR_OK && k == 1024, "write OTHER");
        f_sync(&fr), f_sync(&fo);
    }
    f_close(&fr), f_close(&fo);
    file_is("1:/REC.BIN", want_r, RN, "made");
    file_is("1:/OTHER.BIN", want_o, ON, "made");

    /* where the recording's blocks are, as an app finds them */
    CHECK(f_open(&fr, "1:/REC.BIN", FA_READ) == FR_OK, "open REC to map");
    for (i = 0; i < RN / 512; i++) {
        f_lseek(&fr, i * 512 + 1);
        blk[i] = FFDISK_INTERNAL + fr.sect * 512;
    }
    f_close(&fr);
    {
        unsigned j;
        for (i = 0; i < RN / 512; i++)      /* a sector of REC's that isn't all REC's */
            for (j = 0; j < 8; j++) {
                uint32_t a = (blk[i] & ~4095u) + 512 * j, m, own = 0;
                for (m = 0; m < RN / 512; m++)
                    own |= blk[m] == a;
                shared += !own;
            }
        CHECK(shared, "the test wants REC and OTHER to share sectors");
    }

    /* the rewrite, half of it in the background: the other file reads right at every step */
    busy_erase = 40, busy_program = 3;
    for (i = 0; i < RN; i++)
        img[i] = (uint8_t)(i * 29 + 3);
    CHECK(flashbg_start(blk, img, RN / 1024), "start (first half)");
    CHECK(!flashbg_start(blk, img, 1), "a second start taken while busy");
    while ((r = flashbg_step()) > 0) {
        steps++;
        if (steps % 7 == 0) {
            file_is("1:/OTHER.BIN", want_o, ON, "during");
            reads++;
        }
    }
    CHECK(r == 0 && steps > 20, "first half: %d after %u steps", r, steps);
    memcpy(want_r, img, RN / 2);
    file_is("1:/REC.BIN", want_r, RN, "first half done");
    file_is("1:/OTHER.BIN", want_o, ON, "first half done");

    /* the second half, and a write to OTHER midway: the job is finished first */
    CHECK(flashbg_start(blk + RN / 1024, img + RN / 2, RN / 1024), "start (second half)");
    for (i = 0; i < 30; i++)
        CHECK(flashbg_step() > 0, "second half ended too soon");
    CHECK(f_open(&fo, "1:/OTHER.BIN", FA_WRITE) == FR_OK, "open OTHER to write");
    f_lseek(&fo, 100);
    CHECK(f_write(&fo, "midway", 6, &k) == FR_OK && k == 6, "write OTHER midway");
    f_close(&fo);
    memcpy(want_o + 100, "midway", 6);
    CHECK(!fbg.phase, "the write didn't finish the job first");
    memcpy(want_r + RN / 2, img + RN / 2, RN / 2);
    file_is("1:/REC.BIN", want_r, RN, "second half done");
    file_is("1:/OTHER.BIN", want_o, ON, "after the write midway");

    /* nothing changed: read, compared, nothing erased */
    {
        unsigned long e = erases;
        CHECK(flashbg_start(blk, img, RN / 1024), "start (the same again)");
        CHECK(flashbg_finish() == 0 && erases == e, "the same again erased %lu", erases - e);
    }
    busy_erase = busy_program = 0;

    fp = fopen(argv[1], "wb");
    CHECK(fp && fwrite(flash, 1, FLASH_SIZE, fp) == FLASH_SIZE, "write %s", argv[1]);
    fclose(fp);
    printf("PASS: flashbg: 16 KB rewritten in the background in %u steps, %u blocks of another file in its sectors, "
           "it read right %u times meanwhile, a write midway finished it first\n", steps, shared, reads);
    return 0;
}
