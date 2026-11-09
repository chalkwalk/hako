/* SPDX-License-Identifier: MIT */
/* App loader, for development: flashed once (SYSTEM UPDATE) in place of a single app, it
 * reads APP.BIN from the root of the USB disk into DDR, checks it and starts it. A new app
 * is then tried with: boot menu, USB MSC, copy APP.BIN, power off and on. No SYSTEM UPDATE.
 *
 * APP.BIN is made by `hako pack` from an app linked with sdk/gcc/app.ld at
 * 0xC1800000 (the format: tools/hako/appfile.py). The flash is only read (spiflash.h, fat.h). See README.md. */
#include "lcd.h"
#include "text.h"
#include "spiflash.h"
#include "fat.h"
#define LAUNCH_BOX_ONLY
#include "launch.h"                 /* launch_entry_note: where this loader starts */

extern void _c_int00(void);

#define LINE(n)         (2 + 18 * (n))
#define APP_LOW         0xC1800000u         /* the range `hako pack` accepts: above the loader and its */
#define APP_HIGH        0xC4000000u         /* mailbox, to the top of DDR (v0.1.3; was 0xC2800000), so the
                                             * launcher can sit at the top and leave apps one block */

/* C674x cache control: write back and invalidate everything before running new code */
#define L2WBINV         0x01845004
#define L1PINV          0x01845028
#define L1DWBINV        0x01845044

static uint8_t buf[1024];

static void fail(unsigned n, const char *what)
{
    text(8, LINE(n), what, C_RED, C_BLACK);
    for (;;)
        power_poll();
}

static uint32_t crc_table[256];

static uint32_t crc_add(uint32_t crc, const uint8_t *p, uint32_t n)
{
    crc = ~crc;
    while (n--)
        crc = crc_table[(crc ^ *p++) & 0xFF] ^ crc >> 8;
    return ~crc;
}

static void crc_init(void)
{
    unsigned i, k;
    for (i = 0; i < 256; i++) {
        uint32_t c = i;
        for (k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320u ^ c >> 1 : c >> 1;
        crc_table[i] = c;
    }
}

static void cache_sync(void)
{
    REG32(L1DWBINV) = 1;
    while (REG32(L1DWBINV) & 1)
        ;
    REG32(L2WBINV) = 1;
    while (REG32(L2WBINV) & 1)
        ;
    REG32(L1PINV) = 1;
    while (REG32(L1PINV) & 1)
        ;
}

int main(void)
{
    struct fat_file f;
    const char *err;
    uint32_t addr, size, entry, want, got, t0;
    uint8_t *dst;
    unsigned x, i;
    int n;

    launch_entry_note((uint32_t)_c_int00);  /* for apps' start-up guard (sdk/gcc/start.c) */
    board_init();
    lcd_init();
    fill(0, 0, W, H, C_BLACK);
    backlight_on(127);
    text(8, LINE(0), "Hako loader " HAKO_VERSION, C_CYAN, C_BLACK);

    spiflash_init();
    if ((err = fat_mount()) != 0)
        fail(1, err);
    if (!fat_open("APP.BIN", &f))
        fail(1, "no APP.BIN: copy one with USB MSC");
    x = text(8, LINE(1), "APP.BIN ", C_WHITE, C_BLACK);
    text_dec(x, LINE(1), f.size, C_YELLOW, C_BLACK);

    /* the header, at the start of the first cluster */
    n = fat_read(&f, buf, sizeof buf);
    if (n < 32 || buf[0] != 'e' || buf[1] != 'a' || buf[2] != 'p' || buf[3] != 'p'
            || fat_le32(buf + 4) != 1)
        fail(2, "not an APP.BIN (hako pack)");
    addr = fat_le32(buf + 8);
    size = fat_le32(buf + 12);
    entry = fat_le32(buf + 16);
    want = fat_le32(buf + 20);
    x = text(8, LINE(2), "at ", C_WHITE, C_BLACK);
    x = text_hex(x, LINE(2), addr, 8, C_YELLOW, C_BLACK);
    x = text(x, LINE(2), " entry ", C_WHITE, C_BLACK);
    text_hex(x, LINE(2), entry, 8, C_YELLOW, C_BLACK);
    if (addr < APP_LOW || size > APP_HIGH - addr || entry < addr || entry - addr >= size
            || f.size != 32 + size)
        fail(3, "bad address, size or entry");

    /* the block, straight to its load address */
    dst = (uint8_t *)addr;
    t0 = TSCL;
    for (i = 32; i < (unsigned)n; i++)
        *dst++ = buf[i];
    while ((n = fat_read(&f, dst, 64 * 1024)) > 0) {
        dst += n;
        power_poll();
    }
    if (n < 0)
        fail(3, "read error");
    crc_init();
    got = crc_add(0, (const uint8_t *)addr, size);
    x = text(8, LINE(3), "read in ", C_WHITE, C_BLACK);
    x = text_dec(x, LINE(3), (TSCL - t0) / CYCLES_PER_MS, C_YELLOW, C_BLACK);
    x = text(x, LINE(3), " ms, crc ", C_WHITE, C_BLACK);
    text_hex(x, LINE(3), got, 8, got == want ? C_GREEN : C_RED, C_BLACK);
    if (got != want)
        fail(4, "CRC mismatch: not started");

    text(8, LINE(4), "starting", C_GREEN, C_BLACK);
    delay_ms(300);
    cache_sync();
    ((void (*)(void))entry)();
    fail(5, "the app returned");
    return 0;
}
