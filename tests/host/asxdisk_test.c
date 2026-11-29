/* SPDX-License-Identifier: MIT */
/* Host test of sdk/asxdisk.h, the launcher's side of an install over SysEx: a file put on the
 * internal disk (its folders made; NAME.APP into NAME/), never left half written when the disk
 * fills, and the room FREE answers with (free KB, the cluster, what a file takes now).
 * FatFs against the emulated SPI NOR flash, as ffdisk_test.
 *
 *   asxdisk_test FLASH.img     (read only: the image is not written back) */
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
#define FFDISK_STALL()  ((void)0)

#include "spiflash.h"
#include "spiflash_wr.h"
#include "ffdisk.h"
#include "appsysex.h"
#include "asxdisk.h"

#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: asxdisk: " __VA_ARGS__); fputc('\n', stderr); exit(1); } } while (0)

static uint8_t big[1 << 20];

int main(int argc, char **argv)
{
    static FATFS fs;
    FILINFO fi;
    FIL f;
    UINT n;
    FRESULT r;
    uint32_t kb, cluster, kb2, c2, left;
    FILE *fp;

    CHECK(argc == 2, "usage: asxdisk_test FLASH.img");
    fp = fopen(argv[1], "rb");
    CHECK(fp && fread(flash, 1, FLASH_SIZE, fp) == FLASH_SIZE, "read %s", argv[1]);
    fclose(fp);
    spiflash_init();
    CHECK((r = f_mount(&fs, "1:", 1)) == FR_OK, "mount: %d", r);

    CHECK(asxd_free(&kb, &cluster) == FR_OK && cluster >= 512 && cluster % 512 == 0 && kb > 1000,
          "free: %u KB, cluster %u", (unsigned)kb, (unsigned)cluster);

    /* NAME.APP goes into NAME/; a file deep in an app's folder gets its folders */
    CHECK(asxd_put("SYNTH.APP", big, 1500) == FR_OK, "put SYNTH.APP");
    CHECK(f_stat("1:/SYNTH/SYNTH.APP", &fi) == FR_OK && fi.fsize == 1500, "SYNTH.APP not in SYNTH/");
    CHECK(asxd_put("SYNTH/SOUNDS/WARM/PIANO.SND", big, 3000) == FR_OK, "put a deep file");
    CHECK(f_stat("1:/SYNTH/SOUNDS/WARM/PIANO.SND", &fi) == FR_OK && fi.fsize == 3000, "the deep file");

    /* what a file takes: whole clusters; nothing for a file not there */
    CHECK(asxd_taken("SYNTH/SYNTH.APP") == (1500 + cluster - 1) / cluster * cluster,
          "SYNTH.APP takes %u", (unsigned)asxd_taken("SYNTH/SYNTH.APP"));
    CHECK(asxd_taken("SYNTH/NONE.SND") == 0 && asxd_taken("NOPE/X.SND") == 0, "a file not there takes room");
    CHECK(asxd_free(&kb2, &c2) == FR_OK && c2 == cluster && kb2 < kb, "free after: %u of %u KB", (unsigned)kb2, (unsigned)kb);

    /* the disk filled but for a few clusters: a file too big fails, and is not left there cut short */
    CHECK(f_open(&f, "1:/FILLER.BIN", FA_CREATE_ALWAYS | FA_WRITE) == FR_OK, "open the filler");
    asxd_free(&kb, &cluster);
    for (left = kb * 1024 - 4 * cluster; left; left -= n)
        if (f_write(&f, big, left < sizeof big ? left : sizeof big, &n) != FR_OK || !n)
            break;
    f_close(&f);
    asxd_free(&kb, &cluster);
    CHECK(kb * 1024 <= 6 * cluster, "the filler left %u KB", (unsigned)kb);
    r = asxd_put("SYNTH/SOUNDS/STRINGS.SND", big, 20 * cluster);
    CHECK(r == FR_DENIED, "a file bigger than the room: %d, not FR_DENIED", r);
    CHECK(f_stat("1:/SYNTH/SOUNDS/STRINGS.SND", &fi) == FR_NO_FILE, "the cut-short file was left on the disk");
    asxd_free(&kb2, &c2);
    CHECK(kb2 == kb, "the failed write kept room: %u KB free, %u before", (unsigned)kb2, (unsigned)kb);
    f_unmount("1:");
    printf("PASS: asxdisk: NAME.APP into NAME/, deep folders made, room in whole clusters (%u bytes),"
           " a write the disk can't hold removed\n", (unsigned)cluster);
    return 0;
}
