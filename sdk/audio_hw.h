/* SPDX-License-Identifier: MIT */
/* Audio bring-up shared by the apps: the codec
 * over polled I2C0, and McASP0 transmitting either by CPU writes (audio_start, audio_out)
 * or by EDMA ping-pong blocks (audio_start_dma, audio_block).
 * Values from website/docs/hardware.md ("Audio"), the codec's datasheet and the C6748 TRM.
 * Include after sdk/lcd.h (REG32, delay_ms, psc1_enable). */

#define PSC1_MCASP0     7

/* I2C0 (always clocked from the 24 MHz oscillator; no PSC module) */
#define I2C0            0x01C22000
#define ICOAR           (I2C0 + 0x00)
#define ICSTR           (I2C0 + 0x08)
#define ICCLKL          (I2C0 + 0x0C)
#define ICCLKH          (I2C0 + 0x10)
#define ICCNT           (I2C0 + 0x14)
#define ICSAR           (I2C0 + 0x1C)
#define ICDRR           (I2C0 + 0x18)
#define ICDXR           (I2C0 + 0x20)
#define ICMDR           (I2C0 + 0x24)
#define ICPSC           (I2C0 + 0x30)
#define ICSTR_NACK      (1u << 1)
#define ICSTR_ARDY      (1u << 2)
#define ICSTR_ICRRDY    (1u << 3)
#define ICSTR_ICXRDY    (1u << 4)
#define ICSTR_SCD       (1u << 5)
#define ICSTR_BB        (1u << 12)
#define ICMDR_MST       (1u << 10)
#define CODEC_ADDR      0x18

/* McASP0 */
#define MCASP0          0x01D00000
#define PFUNC           (MCASP0 + 0x10)
#define PDIR            (MCASP0 + 0x14)
#define GBLCTL          (MCASP0 + 0x44)
#define RGBLCTL         (MCASP0 + 0x60)
#define RMASK           (MCASP0 + 0x64)
#define RFMT            (MCASP0 + 0x68)
#define AFSRCTL         (MCASP0 + 0x6C)
#define ACLKRCTL        (MCASP0 + 0x70)
#define AHCLKRCTL       (MCASP0 + 0x74)
#define RTDM            (MCASP0 + 0x78)
#define RINTCTL         (MCASP0 + 0x7C)
#define RSTAT           (MCASP0 + 0x80)
#define SRCTL1          (MCASP0 + 0x184)
#define RCLKRST         (1u << 0)
#define RHCLKRST        (1u << 1)
#define RSRCLR          (1u << 2)
#define RSMRST          (1u << 3)
#define RFRST           (1u << 4)
#define XGBLCTL         (MCASP0 + 0xA0)
#define XMASK           (MCASP0 + 0xA4)
#define XFMT            (MCASP0 + 0xA8)
#define AFSXCTL         (MCASP0 + 0xAC)
#define ACLKXCTL        (MCASP0 + 0xB0)
#define AHCLKXCTL       (MCASP0 + 0xB4)
#define XTDM            (MCASP0 + 0xB8)
#define XINTCTL         (MCASP0 + 0xBC)
#define XSTAT           (MCASP0 + 0xC0)
#define SRCTL0          (MCASP0 + 0x180)
#define XBUF0           (MCASP0 + 0x200)
#define XHCLKRST        (1u << 9)
#define XCLKRST         (1u << 8)
#define XSRCLR          (1u << 10)
#define XSMRST          (1u << 11)
#define XFRST           (1u << 12)
#define XSTAT_XUNDRN    (1u << 0)
#define XSTAT_XDATA     (1u << 5)

/* EDMA3 CC0: McASP0 TX is event/channel 1; PaRAM sets 66/67 hold the two blocks */
#define EDMA_CC0        0x01C00000
#define EDMA_EECR       (EDMA_CC0 + 0x1028)
#define EDMA_EESR       (EDMA_CC0 + 0x1030)
#define EDMA_SECR       (EDMA_CC0 + 0x1040)
#define EDMA_IPR        (EDMA_CC0 + 0x1068)
#define EDMA_ICR        (EDMA_CC0 + 0x1070)
#define EDMA_EMCR       (EDMA_CC0 + 0x0308)
#define EDMA_PARAM(n)   (EDMA_CC0 + 0x4000 + 32 * (n))
#define PSC0            0x01C10000
#define MCASP0_DATA     0x01D02000          /* DMA data port */
#define TX_CH           1
#define RX_CH           0
#define BLOCK_FRAMES    64                  /* 1.33 ms */

/* L2 cache write-back by address: also writes back L1D; harmless if DDR is not cached */
#define L2WBAR          0x01844000
#define L2WWC           0x01844004
#define L2IBAR          0x01844018          /* invalidate L2 and L1D for a block */
#define L2IWC           0x0184401C

#define TIMEOUT         1000000

static int wait_set(uint32_t addr, uint32_t mask)
{
    unsigned n;
    for (n = 0; n < TIMEOUT; n++)
        if ((REG32(addr) & mask) == mask)
            return 1;
    return 0;
}

/* How long a codec transfer may wait, in polls. The set-up keeps TIMEOUT (about 0.4 s); a
 * write made while the music runs (audio_sync_out) waits a few ms at most: one write is about
 * 0.3 ms at 100 kHz, and four timeouts of 0.4 s stalled the audio 1.6 s (2026-11-18). */
static unsigned codec_timeout = TIMEOUT;

static int i2c_wait_set(uint32_t addr, uint32_t mask)
{
    unsigned n;
    for (n = 0; n < codec_timeout; n++)
        if ((REG32(addr) & mask) == mask)
            return 1;
    return 0;
}

static void i2c_init(void)
{
    REG32(ICMDR) = 0;                       /* hold in reset */
    REG32(ICPSC) = 2;                       /* 24 MHz / 3 = 8 MHz module clock */
    REG32(ICCLKL) = 35;                     /* (35 + 5) + (35 + 5) = 80 → 100 kHz SCL */
    REG32(ICCLKH) = 35;
    REG32(ICOAR) = 0x10;
    REG32(ICSAR) = CODEC_ADDR;
    REG32(ICMDR) = 1u << 5;                 /* IRS: out of reset */
}

/* One codec register write: START, address, reg, value, STOP. 1 on ACK.
 * Each byte is put in ICDXR first and then waited for: ICXRDY can still be set from the
 * previous transfer, so waiting first and writing after could overwrite a byte before it
 * went out (step 2 failed that way on the unit, 2026-10-28, after step 1's single write
 * passed). The first byte is loaded before START, as StarterWare's polled flow does. */
static int codec_write_once(uint8_t reg, uint8_t val)
{
    unsigned n;
    /* The last transfer's STOP clears MST a little after SCD shows: a START made in that gap
     * lost MST with it and hung, start pending (ICMDR 0x2220). Back-to-back writes failed every
     * other one that way: SYNC OUT's four (2026-11-24, logged on the unit); at start-up the
     * squares drawn between writes had spaced them out. */
    for (n = 0; REG32(ICSTR) & ICSTR_BB || REG32(ICMDR) & ICMDR_MST; n++)
        if (n > codec_timeout)
            return 0;
    REG32(ICSTR) = ICSTR_NACK | ICSTR_ARDY | ICSTR_SCD;     /* write 1 to clear */
    REG32(ICCNT) = 2;
    REG32(ICDXR) = reg;
    REG32(ICMDR) = 0x2E20;                  /* STT STP MST TRX IRS */
    for (n = 0; !(REG32(ICSTR) & ICSTR_ICXRDY); n++)  /* reg moved to the shift register */
        if (n > codec_timeout || REG32(ICSTR) & ICSTR_NACK)
            return 0;
    REG32(ICDXR) = val;
    if (!i2c_wait_set(ICSTR, ICSTR_SCD))
        return 0;
    return !(REG32(ICSTR) & ICSTR_NACK);
}

/* Read one codec register: START, address + W, reg, repeated START, address + R, value,
 * STOP. -1 on a NACK or timeout. */
static int codec_read(uint8_t reg)
{
    unsigned n;
    for (n = 0; REG32(ICSTR) & ICSTR_BB; n++)
        if (n > TIMEOUT)
            return -1;
    REG32(ICSTR) = ICSTR_NACK | ICSTR_ARDY | ICSTR_SCD;
    REG32(ICCNT) = 1;
    REG32(ICDXR) = reg;
    REG32(ICMDR) = 0x2620;                  /* STT MST TRX IRS, no STOP */
    if (!wait_set(ICSTR, ICSTR_ARDY) || REG32(ICSTR) & ICSTR_NACK)
        return -1;
    REG32(ICCNT) = 1;
    REG32(ICMDR) = 0x2C20;                  /* STT STP MST IRS: receive */
    if (!wait_set(ICSTR, ICSTR_ICRRDY))
        return -1;
    n = REG32(ICDRR) & 0xFF;
    if (!wait_set(ICSTR, ICSTR_SCD))
        return -1;
    return (int)n;
}

/* Registers read back after the codec set-up (codec_rb_reg order), -1 = no answer; shown
 * by a test app next to step 2. */
static const uint8_t codec_rb_reg[4] = { 7, 37, 43, 51 };
static int codec_rb[4];

/* As codec_write_once, but after a failure (a NACK leaves the master mid-transfer) send a
 * STOP and reset the I2C module, so that the next write starts on a clean bus. */
static int codec_write(uint8_t reg, uint8_t val)
{
    if (codec_write_once(reg, val))
        return 1;
    REG32(ICMDR) |= 1u << 11;               /* STP */
    delay_ms(1);
    i2c_init();
    return 0;
}

static const uint8_t codec_regs[][2] = {
    { 0, 0x00 }, { 1, 0x80 },                               /* page 0, soft reset */
    { 9, 0x30 }, { 10, 0x00 },                              /* I2S, 32-bit words, codec slave */
    { 2, 0x22 }, { 7, 0x0A },                               /* fs = MCLK / 512, L/R data paths */
    { 15, 0x00 }, { 16, 0x00 }, { 17, 0xFF }, { 18, 0xFF },
    { 19, 0x04 }, { 22, 0x04 },                             /* LINE1L/R → ADC */
    /* The ADC high-pass, a DC blocker at about 20 Hz (the codec's datasheet, page 1):
     * page 1's coefficients N0, N1, D1 for left then right, then page 0 to use them. Without
     * it the ADC rests at -28 dBFS of DC, above SYNC IN's -42 dBFS threshold: the detector
     * read every frame as a pulse and never saw an edge (sync_in, 2026-11-24). */
    { 0, 0x01 },
    { 65, 0x7F }, { 66, 0xD5 }, { 67, 0x80 }, { 68, 0x2B }, { 69, 0x7F }, { 70, 0xAA },
    { 71, 0x7F }, { 72, 0xD5 }, { 73, 0x80 }, { 74, 0x2B }, { 75, 0x7F }, { 76, 0xAA },
    { 0, 0x00 },
    { 107, 0xC0 }, { 12, 0x50 },
    { 37, 0xE0 }, { 38, 0x10 }, { 41, 0x02 }, { 42, 0x9C },
    { 47, 0x80 }, { 50, 0x80 }, { 51, 0x09 },               /* HPLOUT = L + R */
    { 54, 0x80 }, { 58, 0x09 },                             /* HPLCOM = L */
    { 71, 0x80 }, { 72, 0x09 },                             /* HPRCOM = R */
    { 82, 0x80 }, { 86, 0x09 },                             /* LEFT_LOP = L */
    { 92, 0x80 }, { 93, 0x09 },                             /* RIGHT_LOP = R */
    { 43, 0x00 }, { 44, 0x00 },                             /* DAC volume 0 dB, unmuted */
};

static int mcasp_set(uint32_t bit)
{
    REG32(XGBLCTL) |= bit;
    return wait_set(GBLCTL, bit);
}

static int mcasp_rx_set(uint32_t bit)
{
    REG32(RGBLCTL) |= bit;
    return wait_set(GBLCTL, bit);
}

static void psc0_enable(unsigned module)
{
    if ((REG32(PSC0 + 0x800 + 4 * module) & 0x3F) == 3)
        return;
    REG32(PSC0 + 0xA00 + 4 * module) = (REG32(PSC0 + 0xA00 + 4 * module) & ~0x1Fu) | 3;
    REG32(PSC0 + 0x120) = 1;
    while (REG32(PSC0 + 0x128) & 1)
        ;
    while ((REG32(PSC0 + 0x800 + 4 * module) & 0x3F) != 3)
        ;
}

/* Whole cache lines, as rx_buf: a writeback of one block then covers exactly it (a shared
 * line was harmless for a writeback, unlike an invalidate, but it is one less thing to check). */
/* AUDIO_NBUF output blocks in a ring of PaRAM sets 66, 67 (, 68). Two: a block is filled
 * while the other plays. Three (an app's choice): one more block of output latency (1.33 ms), and
 * a block of slack, so a long pass (the screen) borrows from the queue instead of from the next
 * block's deadline (a busy app at 75-90 %, the screen unseen for seconds, 2026-11-22). */
#ifndef AUDIO_NBUF
#define AUDIO_NBUF      2
#endif
#if AUDIO_NBUF < 2 || AUDIO_NBUF > 3
#error "AUDIO_NBUF: 2 or 3"
#endif
static int32_t dma_buf[AUDIO_NBUF][2 * BLOCK_FRAMES] ALIGNED(128);
static unsigned dma_fill;                   /* the block the CPU fills next */
#if AUDIO_NBUF == 3
static int audio_ahead;                     /* blocks filled that have not begun to play */
static uint32_t audio_due;                  /* TSCL when the block being filled begins to play */
#endif

static void edma_param(unsigned set, const int32_t *src, unsigned link)
{
    volatile uint32_t *p = (volatile uint32_t *)EDMA_PARAM(set);
    p[0] = 0x00101202;                      /* TX OPT (DAM, 32-bit FIFO width, TCC 1) + TCINTEN */
    p[1] = (uint32_t)src;
    p[2] = (2 * BLOCK_FRAMES) << 16 | 4;    /* BCNT words of ACNT 4 bytes, one per TX event */
    p[3] = MCASP0_DATA;
    p[4] = 0 << 16 | 4;                     /* DSTBIDX 0, SRCBIDX 4 */
    p[5] = 0x4000 + 32 * link;             /* LINK; BCNTRLD 0 (unused with CCNT 1) */
    p[6] = 0;
    p[7] = 1;                               /* CCNT */
}

/* Receive (DMA mode only): the codec's ADC, AUX IN on LINE1L/R (SYNC IN shares the left
 * channel; website/docs/hardware.md), into two blocks by EDMA ch 0 with PaRAM sets 64/65.
 * The blocks are whole cache lines, so invalidating them touches nothing else. */
static int32_t rx_buf[2][2 * BLOCK_FRAMES] ALIGNED(128);

#include "audio_dma.h"                     /* audio_dma_forget() */

static void edma_rx_param(unsigned set, int32_t *dst, unsigned link)
{
    volatile uint32_t *p = (volatile uint32_t *)EDMA_PARAM(set);
    p[0] = 0x00100201;                      /* RX OPT: SAM, 32-bit FIFO width, TCC 0, TCINTEN */
    p[1] = MCASP0_DATA;
    p[2] = (2 * BLOCK_FRAMES) << 16 | 4;
    p[3] = (uint32_t)dst;
    p[4] = 4u << 16 | 0;                    /* DSTBIDX 4, SRCBIDX 0 */
    p[5] = 0x4000 + 32 * link;
    p[6] = 0;
    p[7] = 1;
}

static void cache_inv(const void *p, unsigned bytes)
{
    REG32(L2IBAR) = (uint32_t)p;
    REG32(L2IWC) = (bytes + 3) / 4;
    while (REG32(L2IWC))
        ;
}

static void cache_wb(const void *p, unsigned bytes)
{
    REG32(L2WBAR) = (uint32_t)p;
    REG32(L2WWC) = (bytes + 3) / 4;
    while (REG32(L2WWC))
        ;
}

/* Codec reset: GP8[15] (StarterWare pin 144), active low; banks 8/9 = pair 4 */
#define CODEC_RESET     (1u << 15)

/* Pins (StarterWare's I2CPinMuxSetup and McASP pin mux, the C6748 TRM's PINMUX registers); on
 * a normal power-on nothing else sets them, and without them the codec does not ACK (step 1 red
 * on the unit, 2026-10-28):
 * - I2C0 pin mux, PINMUX4[15:8] = 0x22 (SDA/SCL), GP8[15] as an output;
 * - GP8[15] low (codec in reset), 1 ms;
 * - McASP0 pin mux, PINMUX0[27:0] = 0x1111111 and PINMUX2[31:24] = 0x11;
 * - GP8[15] high, 1 ms, then the codec writes. */
static void audio_pins(void)
{
    REG32(KICK0R) = 0x83E70B13;             /* unlock SYSCFG */
    REG32(KICK1R) = 0x95A4F1E0;
    REG32(PINMUX(4)) = (REG32(PINMUX(4)) & ~0xFF00u) | 0x2200;          /* I2C0 SDA, SCL */
    REG32(PINMUX(0)) = (REG32(PINMUX(0)) & 0xF0000000u) | 0x01111111;   /* McASP0 */
    REG32(PINMUX(2)) = (REG32(PINMUX(2)) & 0x00FFFFFFu) | 0x11000000;
    REG32(PINMUX(18)) = (REG32(PINMUX(18)) & ~0xF00u) | 0x800;          /* GP8[15] */
    REG32(PAIR_OUT(4)) &= ~CODEC_RESET;
    REG32(PAIR_DIR(4)) &= ~CODEC_RESET;
    delay_ms(1);
    REG32(PAIR_OUT(4)) |= CODEC_RESET;
    delay_ms(1);
}

/* Set everything up. report(ok) is called once per step (9 steps, numbered 1..9 in
 * README.md); it does not return when ok is 0. */
static void audio_setup(void (*report)(int), int dma)
{
    unsigned i;
    int ok;

    audio_pins();
    i2c_init();
    ok = codec_write(0, 0x00);
    report(ok);                             /* 1: codec ACKs at 0x18 */
    delay_ms(10);
    /* One small square per write at y 80, in codec_regs order: green = ACKed first time,
     * yellow = ACKed on a retry, red = three failures. The soft reset (i == 1) is not
     * ACKed on the unit (the codec resets mid-transfer), so
     * it is sent once and drawn grey. */
    for (i = 0, ok = 1; i < sizeof codec_regs / sizeof codec_regs[0]; i++) {
        unsigned tries = 0;
        uint16_t c;
        if (i == 1) {
            codec_write(codec_regs[i][0], codec_regs[i][1]);
            delay_ms(10);
            c = C_GREY;
        } else {
            while (tries < 3 && !codec_write(codec_regs[i][0], codec_regs[i][1]))
                tries++;
            c = tries == 0 ? C_GREEN : tries < 3 ? C_YELLOW : C_RED;
            if (tries == 3)
                ok = 0;
        }
#ifdef AUDIO_SQUARES_QUIET                  /* an app with its own start-up screen: only trouble shows, */
        fill(8 + 8 * (i % 28), 300 + 8 * (i / 28), 6, 6,    /* at the foot. Good writes still draw (in */
             c == C_YELLOW || c == C_RED ? c : C_BLACK);    /* black): the draw spaces the writes out. */
#else
        fill(8 + 8 * (i % 28), 80 + 8 * (i / 28), 6, 6, c);
#endif
    }
    for (i = 0; i < 4; i++)
        codec_rb[i] = codec_read(codec_rb_reg[i]);
    report(ok);                             /* 2: codec init (small squares say which) */

    psc1_enable(PSC1_MCASP0);
    report(1);                              /* 3: McASP0 powered */
    REG32(XGBLCTL) = 0;
    REG32(XMASK) = 0xFFFFFFFF;
    REG32(XFMT) = dma ? 0x000180F0          /* DMA data port */
                      : 0x000180F8;         /* XBUSEL=1: CPU writes XBUF0 */
    REG32(AFSXCTL) = 0x112;                 /* 2-slot I2S, word-wide FS, generated internally */
    REG32(ACLKXCTL) = 0xA7;                 /* CLKXP=1, CLKXM=1, BCLK = AHCLKX / 8 */
    REG32(AHCLKXCTL) = 0;                   /* AHCLKX (24.576 MHz) comes from outside */
    REG32(XTDM) = 3;
    REG32(XINTCTL) = 0;
    REG32(SRCTL0) = 1;                      /* AXR0 transmits */
    REG32(PFUNC) = 0;
    REG32(PDIR) = (REG32(PDIR) | 0x14000001) & ~0xA0000002u;
    if (dma) {                              /* receive on the TX clocks (ASYNC 0) */
        REG32(RGBLCTL) = 0;
        REG32(RMASK) = 0xFFFFFFFF;
        REG32(RFMT) = 0x000180F0;
        REG32(AFSRCTL) = 0x110;
        REG32(ACLKRCTL) = 0;
        REG32(AHCLKRCTL) = 0;
        REG32(RTDM) = 3;
        REG32(RINTCTL) = 0;
        REG32(SRCTL1) = 2;                  /* AXR1 receives */
    }
    report(mcasp_set(XHCLKRST));            /* 4: high clock released */
    report(mcasp_set(XCLKRST));             /* 5: bit clock released */
    if (dma) {                              /* the RX bits latch on the TX clocks, now running */
        mcasp_rx_set(RHCLKRST);
        mcasp_rx_set(RCLKRST);
    }
    REG32(XSTAT) = 0xFFFF;
    if (dma) {                              /* DMA armed before the serialiser (the TRM's McASP start order) */
        psc0_enable(0);                     /* EDMA3 CC0 */
        psc0_enable(1);                     /* EDMA3 TC0 */
        edma_param(TX_CH, dma_buf[0], 67);
        edma_param(66, dma_buf[0], 67);
        edma_param(67, dma_buf[1], AUDIO_NBUF == 3 ? 68 : 66);
#if AUDIO_NBUF == 3
        edma_param(68, dma_buf[2], 66);
        audio_ahead = 0;
#endif
        cache_wb(dma_buf, sizeof dma_buf);  /* both blocks start silent */
        edma_rx_param(RX_CH, rx_buf[0], 65);
        edma_rx_param(64, rx_buf[0], 65);
        edma_rx_param(65, rx_buf[1], 64);
        REG32(EDMA_ICR) = 1u << RX_CH;
        REG32(EDMA_EMCR) = 1u << RX_CH;
        REG32(EDMA_SECR) = 1u << RX_CH;
        REG32(EDMA_EESR) = 1u << RX_CH;
        REG32(RSTAT) = 0xFFFF;
        mcasp_rx_set(RSRCLR);
        REG32(EDMA_ICR) = 1u << TX_CH;
        REG32(EDMA_EMCR) = 1u << TX_CH;
        REG32(EDMA_SECR) = 1u << TX_CH;
        REG32(EDMA_EESR) = 1u << TX_CH;
        dma_fill = 0;
    }
    report(mcasp_set(XSRCLR));              /* 6: serialiser active */
    if (!dma)
        REG32(XBUF0) = 0;                   /* prime, then start */
    else {
        unsigned n;                         /* the DMA fills XBUF on the first event */
        for (n = 0; n < TIMEOUT && REG32(XSTAT) & XSTAT_XDATA; n++)
            ;
    }
    if (dma) {
        mcasp_rx_set(RSMRST);
        mcasp_rx_set(RFRST);
    }
    report(mcasp_set(XSMRST));              /* 7: state machine */
    report(mcasp_set(XFRST));               /* 8: frame sync running */
    report(wait_set(XSTAT, XSTAT_XDATA));   /* 9: XBUF drained: BCLK is ticking */
}

static void audio_start(void (*report)(int))     { audio_setup(report, 0); }
static void audio_start_dma(void (*report)(int)) { audio_setup(report, 1); }

/* DMA mode: wait until EDMA has finished a block and moved on to the other, and return
 * the finished one for the CPU to fill (BLOCK_FRAMES × {left, right}). Call audio_done
 * after filling it; there are 1.33 ms to do both. */
#ifndef AUDIO_IDLE
#define AUDIO_IDLE()                        /* run while waiting for a block, if defined */
#endif

/* A block the CPU starts filling after it finished is not yet heard wrong: it plays only
 * once the other block has finished, a block later. It is heard wrong (the EDMA replays
 * what it held) when its filling ends after that, or when the loop missed a whole block.
 * Both are audio_late, told by the time (TSCL) of the last finish: measured when the CPU
 * waited for it, else a block after the one before. audio_overrun counts the loop taking
 * longer than a block, heard or not. (On the unit a 2 ms stall now and then was not heard,
 * 3 ms was: a replay each time, `hako listen`.) */
#define AUDIO_BLOCK_CYCLES  (BLOCK_FRAMES * (CYCLES_PER_MS / 48))
static unsigned audio_late;                 /* blocks replayed: filled too late, or not at all */
static unsigned audio_overrun;              /* blocks begun after they finished (heard or not) */
static uint32_t audio_finish;               /* TSCL when the block being filled finished */
static int audio_quiet = 1;                 /* not counted: the first block, or after audio_silence */
static unsigned audio_silences;             /* audio_silence calls: meant gaps, which late can't see */
static uint32_t audio_wait;                 /* cycles spent waiting for a block (AUDIO_IDLE's work in it), summed */
static unsigned audio_waits;                /* blocks that were waited for, counted */
static uint32_t audio_idle_max;             /* the longest AUDIO_IDLE call since the app last took it: an idle
                                             * call running past a block's end makes a late block that the
                                             * count above can't see whole (the finish is taken after it) */

#if AUDIO_NBUF == 3
/* The block playing: channel 1's LINK names the set after it (67: block 0 plays). */
static unsigned audio_playing(void)
{
    unsigned link = (REG32(EDMA_PARAM(TX_CH) + 0x14) & 0xFFFF) - 0x4000;
    return (link / 32 + AUDIO_NBUF - 67) % AUDIO_NBUF;
}
/* Three blocks: everything is read from the hardware, nothing counted from finishes (a finish
 * between testing the flag and clearing it went uncounted, and the counts then refilled a
 * queued block or skipped one, 2026-11-22). Channel 1's LINK says which block plays, its BCNT
 * how far through it is: so when it began, to a word. The queue is the blocks from the one
 * playing to the last filled; full, the end of the one playing is waited for. The last filled
 * block over before now: the loop stalled past the whole queue, and what played since is late. */
#include "audio_ring.h"
static unsigned audio_last;                 /* the block filled last */
static int audio_resumed;                   /* the block being filled is the first after a stall */
static uint32_t audio_last_due;             /* when it began (or begins) to play */
#define AUDIO_WORD_CYCLES (AUDIO_BLOCK_CYCLES / (2 * BLOCK_FRAMES))
static unsigned audio_where(uint32_t *start)
{
    volatile uint32_t *c = (volatile uint32_t *)EDMA_PARAM(TX_CH);
    uint32_t l, n, t;
    do {                                    /* (the link and the count of one block) */
        l = c[5] & 0xFFFF, n = c[2] >> 16, t = TSCL;
    } while ((c[5] & 0xFFFF) != l);
    if (n > 2 * BLOCK_FRAMES)
        n = 2 * BLOCK_FRAMES;
    *start = t - (2 * BLOCK_FRAMES - n) * AUDIO_WORD_CYCLES;
    return ((l - 0x4000) / 32 + AUDIO_NBUF - 67) % AUDIO_NBUF;
}
static int32_t *audio_block(void)
{
    unsigned p, hw;
    uint32_t start, w;
    if (REG32(EDMA_IPR) & 1u << TX_CH) {
        REG32(EDMA_ICR) = 1u << TX_CH;
        if (!audio_quiet)
            audio_overrun++;                /* a finish went by unwaited (the slack used, not heard) */
    }
    p = audio_where(&start);
    audio_resumed = audio_quiet;
    if (audio_quiet)                        /* after a stall: nothing queued; fill what plays next */
        audio_last = p;
    else if ((w = audio_ring_late(start, audio_last_due, AUDIO_BLOCK_CYCLES)) != 0) {
        audio_late += w;                    /* the queue ran dry: replays since (audio_ring.h) */
        audio_last = p;
    }
    audio_quiet = 0;
    hw = (audio_last + AUDIO_NBUF - p) % AUDIO_NBUF;
    if (hw == AUDIO_NBUF - 1) {             /* full: wait for the block playing to end */
        w = TSCL;
        while (audio_where(&start) == p) {
            uint32_t ti = TSCL;
            AUDIO_IDLE();
            ti = TSCL - ti;
            if (ti > audio_idle_max)
                audio_idle_max = ti;
        }
        audio_wait += TSCL - w, audio_waits++;
        REG32(EDMA_ICR) = 1u << TX_CH;
        p = audio_where(&start), hw = (audio_last + AUDIO_NBUF - p) % AUDIO_NBUF;
    }
    audio_finish = start;                   /* (when the block playing began) */
    audio_ahead = (int)hw;
    dma_fill = (p + 1 + hw) % AUDIO_NBUF;
    audio_due = audio_ring_due(start, p, audio_last, AUDIO_NBUF, AUDIO_BLOCK_CYCLES);
    return dma_buf[dma_fill];
}
/* When the next block must be filled by: the screen and the rest of a pass end before it, less
 * that block's audio. */
static uint32_t audio_next_due(void)
{
    return audio_finish + (1 + (uint32_t)audio_ahead) * AUDIO_BLOCK_CYCLES;
}
#else
static int32_t *audio_block(void)
{
    if (REG32(EDMA_IPR) & 1u << TX_CH && audio_quiet)
        REG32(EDMA_ICR) = 1u << TX_CH;      /* after a stall: when it finished is not known, */
    if (REG32(EDMA_IPR) & 1u << TX_CH) {    /* so wait for the next finish (taking it as now */
                                            /* counted a late block whenever one fell in the fill) */
        uint32_t k = (TSCL - audio_finish) / AUDIO_BLOCK_CYCLES;
        audio_overrun++;                    /* already finished: the loop took longer than a block */
        if (k < 1)
            k = 1;
        audio_late += k - 1;                /* finishes missed altogether: each one a replay */
        audio_finish += k * AUDIO_BLOCK_CYCLES;
    } else {
        uint32_t w = TSCL;
        while (!(REG32(EDMA_IPR) & 1u << TX_CH)) {
            uint32_t ti = TSCL;
            AUDIO_IDLE();
            ti = TSCL - ti;
            if (ti > audio_idle_max)
                audio_idle_max = ti;
        }
        audio_finish = TSCL;
        audio_wait += audio_finish - w, audio_waits++;
    }
    audio_quiet = 0;
    REG32(EDMA_ICR) = 1u << TX_CH;
    /* Fill the block the EDMA is not playing, taken from the hardware (not a toggle, which
     * goes out of step for good after one late block: the CPU then writes the block being
     * played and every block starts with data from 128 samples before, the "375 Hz sync"
     * fault). Channel 1 playing set 66's block (dma_buf[0]) links to 67. */
    dma_fill = (REG32(EDMA_PARAM(TX_CH) + 0x14) & 0xFFFF) == 0x4000 + 32 * 67;
    return dma_buf[dma_fill];
}
static uint32_t audio_next_due(void)
{
    return audio_finish + 2 * AUDIO_BLOCK_CYCLES;
}
#endif

/* DMA mode: silence both output blocks, for when the loop will stall (a flash write): the
 * EDMA keeps replaying them, so the output holds at zero until audio_block is used again. */
static void audio_silence(void)
{
    unsigned i;
    for (i = 0; i < 2 * BLOCK_FRAMES; i++)
        dma_buf[0][i] = dma_buf[1][i] = 0;
#if AUDIO_NBUF == 3
    for (i = 0; i < 2 * BLOCK_FRAMES; i++)
        dma_buf[2][i] = 0;
#endif
    cache_wb(dma_buf, sizeof dma_buf);
    audio_quiet = 1, audio_silences++;      /* the stall to come is meant */
}

/* DMA mode: like audio_silence, but the block just filled (a fade to nothing) is heard
 * first: wait for the block playing to end, silence it, wait for the filled one to end,
 * silence that. At most two blocks (2.7 ms); the cut before a stall is then not a click. */
static void audio_drain(void)
{
    unsigned i, b;
#if AUDIO_NBUF == 3
    for (b = 0; b < AUDIO_NBUF; b++) {      /* (three: wait out each block, silence the one done) */
        uint32_t t0 = TSCL;
        unsigned done = (audio_playing() + AUDIO_NBUF - 1) % AUDIO_NBUF;
        while (!(REG32(EDMA_IPR) & 1u << TX_CH) && TSCL - t0 < 2 * AUDIO_BLOCK_CYCLES)
            ;
        REG32(EDMA_ICR) = 1u << TX_CH;
        done = (done + 1) % AUDIO_NBUF;
        for (i = 0; i < 2 * BLOCK_FRAMES; i++)
            dma_buf[done][i] = 0;
        cache_wb(dma_buf[done], sizeof dma_buf[0]);
    }
#else
    for (b = 0; b < 2; b++) {
        uint32_t t0 = TSCL;
        while (!(REG32(EDMA_IPR) & 1u << TX_CH) && TSCL - t0 < 2 * AUDIO_BLOCK_CYCLES)
            ;
        REG32(EDMA_ICR) = 1u << TX_CH;
        for (i = 0; i < 2 * BLOCK_FRAMES; i++)
            dma_buf[dma_fill ^ b ^ 1][i] = 0;
        cache_wb(dma_buf[dma_fill ^ b ^ 1], sizeof dma_buf[0]);
    }
#endif
    audio_quiet = 1;
}

/* SYNC OUT routing (the codec's datasheet; measured at the jacks): on, DAC_L1 leaves
 * HPLOUT and LEFT_LOP (which takes DAC_R1), and HPLCOM (the SYNC OUT jack [strong]) gets
 * +6 dB. The left channel (the left DAC) then carries the pulses, to the headphone jack's tip
 * alone, and the right the audio, mono, to everything else (clock_sync_out). */
static int audio_sync_out(int on)
{
    int ok;
    codec_timeout = 10000;                  /* called while the music runs: a few ms, not 0.4 s */
    ok = codec_write(47, on ? 0x00 : 0x80);
    ok &= codec_write(82, on ? 0x00 : 0x80);
    ok &= codec_write(85, on ? 0x80 : 0x00);
    ok &= codec_write(58, on ? 0x69 : 0x09);
    codec_timeout = TIMEOUT;
    return ok;
}

/* DMA mode: the input block finished most recently (BLOCK_FRAMES × {left, right}, the ADC's
 * 32-bit words), as a copy that stays as it is until the next call. Call after audio_block.
 * Channel 0 is working on the block its LINK does not name next: LINK = set 65 means block 0
 * is being filled, so block 1 is done.
 * A copy, because the DMA starts writing the finished block again one block from now: an
 * app read it through its pass, and a pass that ran long (a screen redraw) read the first
 * word of the next block but one, a sample 128 frames on, in AUX's right channel about 47
 * times a second (2026-11-24; looper_aux counts bad samples on both sides). */
static int32_t rx_copy[2 * BLOCK_FRAMES] ALIGNED(128);
static const int32_t *audio_input(void)
{
    const int32_t *b = (REG32(EDMA_PARAM(RX_CH) + 0x14) & 0xFFFF) == 0x4000 + 32 * 65 ? rx_buf[1] : rx_buf[0];
    unsigned i;
    REG32(EDMA_ICR) = 1u << RX_CH;
    cache_inv(b, sizeof rx_buf[0]);
    for (i = 0; i < BLOCK_FRAMES; i++)      /* left first: the DMA's even word is the codec's right */
        rx_copy[2 * i] = b[2 * i + 1], rx_copy[2 * i + 1] = b[2 * i];
    return rx_copy;
}

/* DMA mode: stop or restart the input transfers (EDMA event enable for channel 0). With
 * them stopped audio_input() keeps returning the last blocks received. */
static void audio_input_enable(int on)
{
    REG32(on ? EDMA_EESR : EDMA_EECR) = 1u << RX_CH;
}

/* The DMA's words in each frame are (right, left): McASP slot 0 falls in WCLK high, which is I2S's
 * right channel (measured 2026-11-24: a hard-left pan came out of LINE OUT R; AUX IN's tip, the
 * left, arrived in the odd word). Taking the even word for left mirrors stereo, SYNC IN and
 * SYNC OUT. Apps fill and read (left, right); the two words are
 * swapped here and in audio_input, once each way. */
static void audio_done(void)
{
    {
        int32_t *b = dma_buf[dma_fill], t;
        unsigned i;
        for (i = 0; i < BLOCK_FRAMES; i++)
            t = b[2 * i], b[2 * i] = b[2 * i + 1], b[2 * i + 1] = t;
    }
    cache_wb(dma_buf[dma_fill], sizeof dma_buf[0]);
#if AUDIO_NBUF == 3
    if (audio_ring_counts(audio_resumed, TSCL, audio_due))
        audio_late++;                       /* it began to play before it was filled */
    audio_ahead++, audio_last = dma_fill, audio_last_due = audio_due;
#else
    if (TSCL - audio_finish > AUDIO_BLOCK_CYCLES || REG32(EDMA_IPR) & 1u << TX_CH)
        audio_late++;                       /* the other block finished too: this one began to play */
#endif
}

/* Write one 32-bit slot (left, right, left, ...), waiting until XBUF0 is free. */
/* Polled mode: write one sample (L, R, L, R ...) once XBUF0 is free. Returns 0, without
 * writing, if XBUF0 did not free up within 1 ms (the transmit clock has stopped), so that
 * a stalled McASP cannot hang the app (it did on the unit, 2026-10-28: no sound, and the
 * power button, polled between samples, did nothing). */
static int audio_out(int32_t sample)
{
    unsigned t0 = TSCL;
    while (!(REG32(XSTAT) & XSTAT_XDATA))
        if (TSCL - t0 > CYCLES_PER_MS)
            return 0;
    REG32(XBUF0) = sample;
    return 1;
}

/* Polled mode: after an underrun (XSTAT.XUNDRN, e.g. while the screen is drawn) or a stall,
 * take the transmitter down to its serialiser, state machine and frame sync and start them
 * again, as audio_setup steps 6-8 do; the clocks keep running. Returns 1 when XBUF0 drains
 * again. [The stall on the unit is presumed to be this: the first sample was written only
 * after step 9's square had been drawn, about 1 ms late.] */
static int audio_restart(void)
{
    REG32(XGBLCTL) &= ~(XFRST | XSMRST | XSRCLR);
    REG32(XSTAT) = 0xFFFF;
    if (!mcasp_set(XSRCLR))
        return 0;
    REG32(XBUF0) = 0;
    if (!mcasp_set(XSMRST) || !mcasp_set(XFRST))
        return 0;
    return wait_set(XSTAT, XSTAT_XDATA);
}
