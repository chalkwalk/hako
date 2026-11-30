/* SPDX-License-Identifier: MIT */
/* STOCK: start the owner's own copy of Sonicware's firmware, unflashed.
 *
 * The owner downloads Sonicware's update file and puts it beside this app, STOCK/ELZ_1.BIN. The
 * file is a cmtd container whose SYSTEM entry (an mmtd block) holds the firmware as sections, each
 * with a load address, and an entry point. The stock bootloader copies the sections to DDR and
 * jumps. Nothing in the file is signed or compressed. This app does the same from the disk, so the
 * stock instrument starts without a flash and without anything of Sonicware's in Hako.
 *
 * The launcher lists it as STOCK like any other app, and it can be made the default: the unit then
 * starts the stock instrument at power-on, and MENU held at power-on gives the launcher.
 *
 * It must be started from the disk, not over USB: `hako run` starts the watchdog, which can't be
 * stopped, and the stock firmware doesn't kick it.
 *
 * What the stock firmware gets differs from what its bootloader hands over, and three things
 * mattered (found on the unit, 2026-11-28): its start-up drops the power-hold pin for a while,
 * relying on the power button still being held from the power-on (so the keeper, below); it never
 * sets the panel's window, only writes pixels (so the full screen, as at the panel's reset); and
 * it expects the LCD controller, USB0 and McASP0 as at power-on (so each through a reset). Before
 * the jump, the rescue timer, interrupts and the audio DMA are stopped too, and the caches written
 * back. The sections must lie below the loader's address, well below this app, so copying them
 * overwrites nothing that runs. */
#include <stdio.h>
#define CON_Y0 40
#include "app.h"
#include "ffdisk.h"
#include "keeper.h"

#define STOCK_TOP       0xC141B480u         /* the sections must end below the loader's address: every
                                             * stock release does, and a loader image (ours, left in the
                                             * root as ELZ_1.BIN) doesn't, so STOCK can't start a loop */
#define STOCK_BOTTOM    0xC0000000u
#define STOCK_MAX       (6u << 20)          /* v7's file is 3.07 MB */
#define T_SYSTEM        3                   /* cmtd entry type: the mmtd block */

static uint8_t img[STOCK_MAX] NOINIT ALIGNED(8);
static FATFS fs;
static char dir[LAUNCH_HOME_LEN] = "1:/STOCK";
static uint32_t crc_table[256];

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* zlib's CRC-32 over the block with its own CRC field (at crc_off) counted as zeros */
static uint32_t crc_skip(const uint8_t *p, uint32_t n, uint32_t crc_off)
{
    uint32_t i, crc = 0xFFFFFFFFu;
    unsigned k;
    if (!crc_table[1])
        for (i = 0; i < 256; i++) {
            uint32_t c = i;
            for (k = 0; k < 8; k++)
                c = c & 1 ? 0xEDB88320u ^ c >> 1 : c >> 1;
            crc_table[i] = c;
        }
    for (i = 0; i < n; i++) {
        uint8_t b = i - crc_off < 4 ? 0 : p[i];
        crc = crc_table[(crc ^ b) & 0xFF] ^ crc >> 8;
        if (!(i & 0xFFFF))
            power_poll();
    }
    return ~crc;
}

static void say(unsigned row, const char *s, uint16_t colour)
{
    fill(0, CON_Y0 + row * 15, W, 15, C_BLACK);
    text(8, CON_Y0 + row * 15, s, colour, C_BLACK);
}

/* The file read and checked: the mmtd block's offset in img, or a reason in *why */
static uint32_t load(uint32_t *len, const char **why)
{
    char path[LAUNCH_HOME_LEN + 16];
    FIL f;
    UINT n;
    uint32_t i, count, off = 0, size = 0, got = 0, want;
    strcpy(path, dir);
    strcat(path, "/ELZ_1.BIN");
    if (f_mount(&fs, "1:", 1) != FR_OK)
        return *why = "no FAT on the internal disk", 0;
    if (f_open(&f, path, FA_READ) != FR_OK)
        return *why = "no ELZ_1.BIN in STOCK/", 0;
    want = f_size(&f);
    if (want > STOCK_MAX || want < 64) {
        f_close(&f);
        return *why = "ELZ_1.BIN: not the right size", 0;
    }
    while (got < want) {              /* in pieces: the power button stays alive */
        if (f_read(&f, img + got, 64 << 10, &n) != FR_OK || !n)
            break;
        got += n;
        power_poll();
    }
    f_close(&f);
    if (got != want)
        return *why = "ELZ_1.BIN: read failed", 0;
    *len = got;
    if (memcmp(img, "cmtd", 4) || le32(img + 4) != 1)
        return *why = "ELZ_1.BIN: not a firmware file", 0;
    if (crc_skip(img, got, 12) != le32(img + 12))
        return *why = "ELZ_1.BIN: damaged (CRC)", 0;
    count = le32(img + 16);
    for (i = 0; i < count && 20 + 24 * (i + 1) <= got; i++) {
        const uint8_t *e = img + 20 + 24 * i;
        if (le32(e) == T_SYSTEM)
            off = le32(e + 16), size = le32(e + 20);
    }
    if (!size || off > got || size > got - off || size < 0x24 || memcmp(img + off, "mmtd", 4))
        return *why = "ELZ_1.BIN: no SYSTEM part", 0;
    if (le32(img + off + 0x10) != size || crc_skip(img + off, size, 0x14) != le32(img + off + 0x14))
        return *why = "ELZ_1.BIN: SYSTEM damaged", 0;
    return off;
}

/* Each section inside the block, and where it goes below the loader; the entry among them */
static int sections_ok(const uint8_t *m, uint32_t size)
{
    uint32_t i, p = 0x24, n = le32(m + 0x1C), entry = le32(m + 0x18);
    int entry_in = 0;
    if (n == 0 || n > 64)
        return 0;
    for (i = 0; i < n; i++) {
        uint32_t addr, len;
        if (p + 12 > size || memcmp(m + p, "sect", 4))
            return 0;
        addr = le32(m + p + 4), len = le32(m + p + 8);
        if (len > size - p - 12 || addr < STOCK_BOTTOM || addr > STOCK_TOP || len > STOCK_TOP - addr)
            return 0;
        entry_in |= entry >= addr && entry - addr < len;
        p += 12 + len;
    }
    return entry_in && p == size;
}

static void cache_all(void)
{
    REG32(0x01845044u) = 1;                 /* L1D write back and invalidate */
    while (REG32(0x01845044u) & 1)
        ;
    REG32(0x01845004u) = 1;                 /* L2 write back and invalidate */
    while (REG32(0x01845004u) & 1)
        ;
    REG32(0x01845028u) = 1;                 /* L1P invalidate */
    while (REG32(0x01845028u) & 1)
        ;
}

/* A PSC1 module through reset and back on: its registers as at power-on, as the stock firmware
 * expects of what the bootloader didn't use (the LCD controller, USB0, McASP0) */
static void psc1_reset(unsigned module)
{
    unsigned state;
    for (state = 0; state <= 3; state += 3) {   /* SwRstDisable, then Enable */
        while (REG32(PSC1_BASE + 0x128) & 1)
            ;
        REG32(PSC1_BASE + 0xA00 + 4 * module) = (REG32(PSC1_BASE + 0xA00 + 4 * module) & ~0x1Fu) | state;
        REG32(PSC1_BASE + 0x120) = 1;
        while (REG32(PSC1_BASE + 0x128) & 1)
            ;
        while ((REG32(PSC1_BASE + 0x800 + 4 * module) & 0x1F) != state)
            ;
    }
}

/* An app with sound (sdk/audio_hw.h) leaves the codec's side running, which the launcher alone
 * never touches: I2C0 out of reset, McASP0 and I2C0 on their pins, the codec's reset pin GP8[15] an
 * output, EDMA events pending. Started after one (Shuttle, then the launcher, then STOCK), the stock
 * firmware hung at its start, the power button dead; from a power-on it starts (the owner, twice,
 * 2026-11-29). The registers compared over the lab after a power-on and after Shuttle differed
 * only in these (and the backlight's duty), so they go back as found after a power-on. */
#define I2C0_ICMDR      0x01C22024u
#define I2C0_ICIMR      0x01C22004u
#define EDMA0_ECR       0x01C01008u
#define EDMA0_EECR      0x01C01028u
#define EDMA0_SECR      0x01C01040u
#define EDMA0_ICR       0x01C01070u
#define GPIO_DIR89      0x01E260B0u
#define GPIO_OUT89      0x01E260B4u
static void audio_as_at_power_on(void)
{
    REG32(I2C0_ICMDR) = 0;                  /* held in reset, as stock's set-up expects to find it */
    REG32(I2C0_ICIMR) = 0;
    REG32(PINMUX(0)) &= 0xF0000000u;        /* McASP0's pins back to their power-on function */
    REG32(PINMUX(2)) &= 0x00FFFFFFu;
    REG32(PINMUX(4)) &= ~0xFF00u;           /* and I2C0's */
    REG32(GPIO_OUT89) &= ~(1u << 15);       /* GP8[15], the codec's reset: an input again */
    REG32(GPIO_DIR89) |= 1u << 15;
    if ((REG32(PSC0_BASE + 0x800) & 0x1F) == 3) {   /* EDMA3 CC0 on: no event left waiting */
        REG32(EDMA0_EECR) = 0xFFFFFFFFu;
        REG32(EDMA0_ECR) = 0xFFFFFFFFu;
        REG32(EDMA0_SECR) = 0xFFFFFFFFu;
        REG32(EDMA0_ICR) = 0xFFFFFFFFu;
    }
}

/* A PSC1 module off (SwRstDisable), as after a power-on: McASP0, which the launcher never uses */
static void psc1_off(unsigned module)
{
    while (REG32(PSC1_BASE + 0x128) & 1)
        ;
    REG32(PSC1_BASE + 0xA00 + 4 * module) &= ~0x1Fu;
    REG32(PSC1_BASE + 0x120) = 1;
    while (REG32(PSC1_BASE + 0x128) & 1)
        ;
    while (REG32(PSC1_BASE + 0x800 + 4 * module) & 0x1F)
        ;
}

/* The power keeper (keeper.S) onto PRU0, started: the stock firmware's start-up drops the power
 * pins, relying on the power button being held as at a power-on, which it isn't when the launcher
 * starts it. The PRU, which the stock firmware doesn't use, sets them again every 11 us for about
 * 6 s, then halts. Nothing of the stock firmware is changed. */
#define PRU0_DRAM       0x01C30000u
#define PRU0_CONTROL    0x01C37000u
#define PRU0_IRAM       0x01C38000u
#define PSC0_PRU        13
#define KEEP_TIMES      550000u             /* x about 11 us */
static void keeper_start(uint32_t bits)
{
    unsigned i;
    while (REG32(PSC0_BASE + 0x128) & 1)
        ;
    REG32(PSC0_BASE + 0xA00 + 4 * PSC0_PRU) = (REG32(PSC0_BASE + 0xA00 + 4 * PSC0_PRU) & ~0x1Fu) | 3;
    REG32(PSC0_BASE + 0x120) = 1;
    while (REG32(PSC0_BASE + 0x128) & 1)
        ;
    REG32(PRU0_CONTROL) = 0;                /* held in reset, its program counter from 0 */
    for (i = 0; i < sizeof keeper_code / 4; i++)
        REG32(PRU0_IRAM + 4 * i) = keeper_code[i];
    REG32(PRU0_DRAM + 0) = bits;
    REG32(PRU0_DRAM + 4) = KEEP_TIMES;
    REG32(PRU0_DRAM + 8) = PAIR_OUT(2) + 4; /* SET_DATA45 */
    REG32(PRU0_CONTROL) = 3;                /* out of reset, running */
}

/* Everything this app and the launcher left running stopped; the sections into place; the jump.
 * From here nothing may live below STOCK_TOP but the copy loop's destinations. */
static void start(const uint8_t *m)
{
    uint32_t i, p = 0x24, n = le32(m + 0x1C), entry = le32(m + 0x18);
    rescue_off();                           /* its timer and vectors: ours, not the stock's */
    CREG_SET(CSR, CSR & ~1u);
    CREG_SET(IER, 0);
    CREG_SET(ICR, 0xFFF0);
    audio_dma_forget();
    REG32(GBLCTL) = 0;                      /* McASP0 stopped */
    usb_disconnect();
    delay_ms(20);
    lcd_window(0, 0, W, H);                 /* the panel's window as at its reset: the stock firmware
                                             * only writes pixels, into whatever window was left */
    psc1_reset(PSC1_LCDC);
    psc1_reset(PSC1_USB0);
    audio_as_at_power_on();
    psc1_off(PSC1_MCASP0);
    for (i = 0; i < n; i++) {
        uint32_t addr = le32(m + p + 4), len = le32(m + p + 8);
        memcpy((void *)(uintptr_t)addr, m + p + 12, len);
        p += 12 + len;
    }
    keeper_start(REG32(PAIR_OUT(2)) & (PWR_HOLD | PWR_GP4_15));
    cache_all();
    ((void (*)(void))entry)();
    for (;;)
        ;
}

int main(void)
{
    const char *why = 0;
    uint32_t len = 0, off;
    char buf[48];

    app_begin();
    text(8, 12, "Stock firmware", C_CYAN, C_BLACK);
    if (REG32(WD_WDTCR) & WD_WDEN)          /* a RAM-run since power-on started it; nothing stops it,
                                             * and stock doesn't kick it: off 8 s in (the owner, 2026-11-29) */
    {
        con_print(CON_ROWS - 2, 0, "an app came from the computer:", C_RED);
        app_halt("switch off and on, then STOCK");
    }
    launch_home(dir, sizeof dir);
    say(0, "reading STOCK/ELZ_1.BIN", C_WHITE);
    off = load(&len, &why);
    if (!why && !sections_ok(img + off, le32(img + off + 0x10)))
        why = "ELZ_1.BIN: not Sonicware's firmware";
    if (why)
        app_halt(why);
    snprintf(buf, sizeof buf, "SYSTEM v%lu.%lu build %lu",
             (unsigned long)le32(img + off + 4), (unsigned long)le32(img + off + 8),
             (unsigned long)le32(img + off + 12));
    say(1, buf, C_WHITE);
    if (le32(img + off + 4) != 7 || le32(img + off + 8) != 0) {
        say(3, "tested with v7.0 only", C_YELLOW);
        delay_ms(1500);
    }
    say(2, "starting Sonicware's firmware", C_GREY);
    delay_ms(300);
    start(img + off);
    return 0;
}
