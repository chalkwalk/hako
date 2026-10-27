/* SPDX-License-Identifier: MIT */
/* Read-only access to the SPI flash on SPI0, CS0, polled, for the standalone apps. Include
 * after lcd.h. The flash holds BOOT, PRESET, SYSTEM, the user regions and the 8 MB FAT
 * (website/docs/hardware.md, "Flash and boot").
 *
 * READ ONLY ON PURPOSE: only the JEDEC ID (0x9F), read status (0x05) and read (0x03)
 * commands are ever sent. No write-enable, program or erase command exists in this file.
 *
 * The set-up follows TI's StarterWare SPI driver and the C6748 TRM's SPI chapter: SPI0 out
 * of reset, master with its internal clock (SPIGCR1 = 3), SPIPC0 = 0xE01 (SOMI, SIMO, CLK,
 * SCS0 as SPI pins), 8-bit characters, MSB first. The module clock is 186 MHz;
 * prescale 15 gives 11.6 MHz, within any flash's plain READ (0x03) limit. Data are taken
 * on mode 0 (POLARITY 0, PHASE 1 in TI's terms) [guess: SPI NOR flash supports mode 0].
 * The pins are left as they are: the bootloader reads SYSTEM over SPI0 on every boot. */

#define SPI0            0x01C41000
#define SPIGCR0         (SPI0 + 0x00)
#define SPIGCR1         (SPI0 + 0x04)
#define SPIFLG          (SPI0 + 0x10)
#define SPIPC0          (SPI0 + 0x14)
#define SPIDAT1         (SPI0 + 0x3C)
#define SPIBUF          (SPI0 + 0x40)
#define SPIDELAY        (SPI0 + 0x48)
#define SPIDEF          (SPI0 + 0x4C)
#define SPIFMT0         (SPI0 + 0x50)
#define SPIBUF_RXEMPTY  (1u << 31)
#define SPIDAT1_CSHOLD  (1u << 28)
#define SPIFLG_TXINT    (1u << 9)          /* SPIDAT1 free for the next byte */
#define SPIDAT1_CS0     (0xFEu << 16)       /* CSNR: CS0 driven low during the transfer */

#define PSC0_BASE       0x01C10000
#define PSC0_SPI0       4

static void spi0_power(void)
{
    if ((REG32(PSC0_BASE + 0x800 + 4 * PSC0_SPI0) & 0x3F) == 3)
        return;
    REG32(PSC0_BASE + 0xA00 + 4 * PSC0_SPI0) = (REG32(PSC0_BASE + 0xA00 + 4 * PSC0_SPI0) & ~0x1Fu) | 3;
    REG32(PSC0_BASE + 0x120) = 1;
    while (REG32(PSC0_BASE + 0x128) & 1)
        ;
    while ((REG32(PSC0_BASE + 0x800 + 4 * PSC0_SPI0) & 0x3F) != 3)
        ;
}

static void spiflash_init(void)
{
    spi0_power();
    REG32(SPIGCR0) = 0;                     /* reset */
    delay_ms(1);
    REG32(SPIGCR0) = 1;                     /* out of reset */
    REG32(SPIGCR1) = 3;                     /* CLKMOD, MASTER */
    REG32(SPIPC0) = 0xE01;                  /* SOMI, SIMO, CLK, SCS0 */
    /* PHASE 1, prescale 5 (31 MHz from 186), 8-bit, MSB first. Reads were checked alike on the
     * unit at every clock up to 46.5 MHz. Above 31 the read loop is the limit
     * (a sector 0.148 ms at 31, 37 and 46.5), so 31 keeps the margin for nothing. */
    REG32(SPIFMT0) = 1u << 16 | 5u << 8 | 8;
    REG32(SPIDELAY) = 0;
    REG32(SPIDEF) = 0xFF;                   /* chip selects high when idle */
    REG32(SPIGCR1) |= 1u << 24;             /* ENABLE */
}

/* One byte each way; hold keeps CS0 low after it. Returns -1 on a timeout. */
static int spi_byte(uint8_t out, int hold)
{
    unsigned t0 = TSCL;
    uint32_t buf;
    REG32(SPIDAT1) = (hold ? SPIDAT1_CSHOLD : 0) | SPIDAT1_CS0 | out;
    while ((buf = REG32(SPIBUF)) & SPIBUF_RXEMPTY)
        if (TSCL - t0 > CYCLES_PER_MS)
            return -1;
    return buf & 0xFF;
}

/* The three JEDEC ID bytes (manufacturer, type, capacity) as 0xMMTTCC; -1 on a timeout. */
static int32_t spiflash_id(void)
{
    int a, b, c;
    if (spi_byte(0x9F, 1) < 0)
        return -1;
    a = spi_byte(0, 1);
    b = spi_byte(0, 1);
    c = spi_byte(0, 0);
    if (a < 0 || b < 0 || c < 0)
        return -1;
    return a << 16 | b << 8 | c;
}

/* Status register 1; -1 on a timeout. */
static int spiflash_status(void)
{
    if (spi_byte(0x05, 1) < 0)
        return -1;
    return spi_byte(0, 0);
}

/* An erase or program left running in the flash (flashbg.h): anything else on the flash
 * waits for it first (an erase: typically 50 ms, at most 300). And a sector flashbg.h is
 * rewriting reads as it will be (spiflash_overlay: 1 if it gave the bytes; 0 unset). */
static unsigned spiflash_inflight;
static int (*spiflash_overlay)(uint32_t addr, uint8_t *dst, unsigned n);
/* 1 while an erase or program left running still has the flash (no waiting): a reader that
 * can come back later (the computer's, usbmsc.h) does, rather than hold the loop and its audio
 * the 50 ms of an erase. */
static int spiflash_busy(void)
{
    int sr;
    if (!spiflash_inflight)
        return 0;
    sr = spiflash_status();
    if (sr >= 0 && sr & 1)
        return 1;
    spiflash_inflight = 0;
    return 0;
}
static void spiflash_settle(void)
{
    unsigned t0 = TSCL;
    while (spiflash_inflight) {
        int sr = spiflash_status();
        if ((sr >= 0 && !(sr & 1)) || TSCL - t0 > 400 * CYCLES_PER_MS)
            spiflash_inflight = 0;
    }
}

/* Read n bytes from flash address addr (24-bit: the first 16 MB). 0 on a timeout. */
static int spiflash_read(uint32_t addr, uint8_t *dst, unsigned n)
{
    unsigned i;
    if (n == 0)
        return 1;
    if (spiflash_overlay && spiflash_overlay(addr, dst, n))
        return 1;
    if (spiflash_inflight)
        spiflash_settle();
    if (spi_byte(0x03, 1) < 0 || spi_byte(addr >> 16, 1) < 0 || spi_byte(addr >> 8, 1) < 0
            || spi_byte(addr, 1) < 0)
        return 0;
    /* Pipelined: the next byte goes out while this one is read, so the bus never waits on the
     * loop (0.47 ms a sector byte by byte at 11.6 MHz; 0.148 so at 31). One ahead at most:
     * the receive buffer holds one, and TXINTFLG says the shift register took the last. */
    REG32(SPIDAT1) = (n > 1 ? SPIDAT1_CSHOLD : 0) | SPIDAT1_CS0;
    for (i = 0; i < n; i++) {
        unsigned t0;
        uint32_t buf;
        if (i + 1 < n) {
            t0 = TSCL;
            while (!(REG32(SPIFLG) & SPIFLG_TXINT))
                if (TSCL - t0 > CYCLES_PER_MS)
                    return 0;
            REG32(SPIDAT1) = (i + 2 < n ? SPIDAT1_CSHOLD : 0) | SPIDAT1_CS0;
        }
        t0 = TSCL;
        while ((buf = REG32(SPIBUF)) & SPIBUF_RXEMPTY)
            if (TSCL - t0 > CYCLES_PER_MS)
                return 0;
        dst[i] = (uint8_t)buf;
    }
    return 1;
}
