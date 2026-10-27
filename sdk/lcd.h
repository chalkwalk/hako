/* SPDX-License-Identifier: MIT */
/* LCD bring-up shared by the apps.
 * Register use follows website/docs/hardware.md ("Display") and TI's StarterWare raster.c.
 * lcd_init() relies only on what the first test app showed to work on the unit. */
#include <stdint.h>
#include "cc.h"                          /* TI or GCC: control registers, NOINIT */

#define REG32(a)        (*(volatile uint32_t *)(a))
#define REG16(a)        (*(volatile uint16_t *)(a))

/* PSC1 */
#define PSC1            0x01E27000
#define PSC_PTCMD       (PSC1 + 0x120)
#define PSC_PTSTAT      (PSC1 + 0x128)
#define PSC_MDSTAT(n)   (PSC1 + 0x800 + 4 * (n))
#define PSC_MDCTL(n)    (PSC1 + 0xA00 + 4 * (n))
#define PSC1_GPIO       3
#define PSC1_LCDC       16

/* GPIO banks 8/9: LCD reset is GP8[14], active low */
#define GPIO_B89        (0x01E26000 + 0x10 + 0x28 * 4)
#define GPIO_DIR        (GPIO_B89 + 0x00)
#define GPIO_SET        (GPIO_B89 + 0x08)
#define GPIO_CLR        (GPIO_B89 + 0x0C)
#define LCD_RESET       (1u << 14)

#define SYSCFG1_PUPD_ENA 0x01E2C00C

/* GPIO bank pairs: registers at 0x01E26010 + 0x28 * pair; even bank = low half */
#define GPIO_PAIR(p)    (0x01E26010 + 0x28 * (p))
#define PAIR_DIR(p)     (GPIO_PAIR(p) + 0x00)
#define PAIR_OUT(p)     (GPIO_PAIR(p) + 0x04)
#define PAIR_IN(p)      (GPIO_PAIR(p) + 0x10)

/* LCDC in LIDD mode */
#define LCDC            0x01E13000
#define LCD_CTRL        (LCDC + 0x04)
#define LIDD_CTRL       (LCDC + 0x0C)
#define LIDD_CS0_CONF   (LCDC + 0x10)
#define LIDD_CS0_ADDR   (LCDC + 0x14)
#define LIDD_CS0_DATA   (LCDC + 0x18)

/* eHRPWM1 drives the backlight; the bootloader configures it and leaves duty 0 */
#define EHRPWM1         0x01F02000
#define PWM_CMPA        (EHRPWM1 + 0x12)
#define PWM_CMPB        (EHRPWM1 + 0x14)

#define W 240
#define H 320

/* Pixel words as the panel shows them. On the unit (2026-10-28) 0xF800 showed as blue
 * and 0x001F as red: the panel's order is BGR, whatever MADCTL suggests. */
#define BGR565(r, g, b) ((uint16_t)(((b) >> 3) << 11 | ((g) >> 2) << 5 | (r) >> 3))
#define C_BLACK         BGR565(0, 0, 0)
#define C_WHITE         BGR565(255, 255, 255)
#define C_RED           BGR565(255, 0, 0)
#define C_GREEN         BGR565(0, 255, 0)
#define C_BLUE          BGR565(0, 0, 255)
#define C_YELLOW        BGR565(255, 255, 0)
#define C_CYAN          BGR565(0, 255, 255)
#define C_MAGENTA       BGR565(255, 0, 255)
#define C_GREY          BGR565(32, 32, 32)

/* Cache control (C674x megamodule) */
#define L1PCFG          0x01840020
#define L1DCFG          0x01840040
#define MAR(n)          (0x01848000 + 4 * (n))  /* MARn covers 16 MB at n << 24 */

/* eHRPWM1 setup (website/docs/hardware.md, "Backlight"), in case the bootloader did not */
#define PSC1_EHRPWM     17
#define KICK0R          0x01C14038
#define KICK1R          0x01C1403C
#define PINMUX(n)       (0x01C14120 + 4 * (n))
#define PINMUX5         PINMUX(5)
#define CFGCHIP1        0x01C14180
#define PWM_TBCTL       (EHRPWM1 + 0x00)
#define PWM_TBPRD       (EHRPWM1 + 0x0A)
#define PWM_CMPCTL      (EHRPWM1 + 0x0E)
#define PWM_AQCTLA      (EHRPWM1 + 0x16)
#define PWM_AQCTLB      (EHRPWM1 + 0x18)

/* Delays count CPU cycles (TSCL; board_init starts it), so they hold with or without the
 * cache. The CPU runs at 372 MHz: on the unit (2026-10-28) a test app, timing 48 kHz audio
 * frames against TSCL with 456 000 cycles per ms, read 58842 Hz = 48000 * 456 / 372. That
 * also fits eHRPWM's 186 MHz input (SYSCLK2 = CPU / 2). */
#define CYCLES_PER_MS   372000u
#include "watchdog.h"                      /* wd_kick() in power_poll() */

static void delay_ms(unsigned ms)
{
    while (ms--) {
        unsigned t0 = TSCL;
        while (TSCL - t0 < CYCLES_PER_MS)
            ;
    }
}

static void psc1_enable(unsigned module)
{
    if ((REG32(PSC_MDSTAT(module)) & 0x3F) == 3)
        return;
    REG32(PSC_MDCTL(module)) = (REG32(PSC_MDCTL(module)) & ~0x1Fu) | 3;
    REG32(PSC_PTCMD) = 1;
    while (REG32(PSC_PTSTAT) & 1)
        ;
    while ((REG32(PSC_MDSTAT(module)) & 0x3F) != 3)
        ;
}

/* Caches: from the bootloader's hand-off the app ran about 50× slower than planned, so they
 * are off. Turning them on as below worked on the unit (2026-10-28).
 * DMA buffers must be written back (L2WBAR, see sdk/audio_hw.h). */
static void ddr_cacheable(void)             /* MAR192-199: 0xC0000000-0xC7FFFFFF */
{
    unsigned n;
    for (n = 192; n < 200; n++)
        REG32(MAR(n)) |= 1;
}

static void l1p_cache_on(void)
{
    REG32(L1PCFG) = 7;                      /* 32 KB cache */
    (void)REG32(L1PCFG);                    /* read back: the mode change is complete */
}

static void l1d_cache_on(void)
{
    REG32(L1DCFG) = 7;
    (void)REG32(L1DCFG);
}

static void pinmux_init(void);
static void gpio_init(void);
static void power_init(void);

/* Start-up shared by the standalone apps: cycle counter, caches, the pin mux and GPIO
 * directions. */
static void board_init(void)
{
    CREG_SET(TSCL, 0);                      /* any write starts the counter */
    ddr_cacheable();
    l1p_cache_on();
    l1d_cache_on();
    pinmux_init();
    gpio_init();
}

/* The pin mux (the C6748 TRM's PINMUX registers; read back on the unit): LCD_D[15:0] and LCD
 * control, and the GPIOs. On a normal power-on nothing else sets them and the panel stays white; the boot-menu route worked only because
 * the bootloader had already set them up for its own screen. */
static void pinmux_init(void)
{
    REG32(KICK0R) = 0x83E70B13;             /* unlock SYSCFG */
    REG32(KICK1R) = 0x95A4F1E0;
    REG32(PINMUX(16)) = (REG32(PINMUX(16)) & 0x000000FFu) | 0x22222200;  /* LCD function */
    REG32(PINMUX(17)) = 0x22222222;
    REG32(PINMUX(18)) = (REG32(PINMUX(18)) & 0x00FFFF00u) | 0x22000022;
    REG32(PINMUX(19)) = (REG32(PINMUX(19)) & 0x00FFFF00u) | 0x02000022;
    REG32(PINMUX(18)) = (REG32(PINMUX(18)) & ~0xFF00u) | 0x8800;        /* GP8[14] LCD reset, GP8[15] */
    REG32(PINMUX(6)) = (REG32(PINMUX(6)) & 0xFFFu) | 0x88888000;         /* GP2[0..4] key rows */
    REG32(PINMUX(7)) = 0x88888888;          /* GP3[8..15]: encoders, button rows GP3[12..15] */
    REG32(PINMUX(8)) = (REG32(PINMUX(8)) & 0xFF000000u) | 0x00888888;   /* GP3[2..7] encoders */
    REG32(PINMUX(9)) = 0x88888888;          /* GP4[8..15], power button GP4[13] */
    REG32(PINMUX(10)) = (REG32(PINMUX(10)) & 0xFFFFu) | 0x88880000;     /* GP4[0..3] button columns */
    REG32(PINMUX(11)) = 0x88888888;         /* GP5[8..15] */
    REG32(PINMUX(12)) = 0x88888888;         /* GP5[0..7] key columns */
}

/* GPIO directions and levels (read back on the unit, 2026-10-28):
 * - bank 5 = 0x8000 (GP5[15] high, GP5[8..14] low), direction 0x00FF (GP5[0..7] key columns
 *   in, GP5[8..15] out). What GP5[15] drives is [open]; the keys read nothing without it.
 * - bank 2 all outputs (key rows GP2[0..4]).
 * - bank 3 direction 0x0FFF (GP3[0..11] in, button rows GP3[12..15] out).
 * Bank 3 bits 2..11 are the five encoders' A/B pairs. */
static void gpio_init(void)
{
    /* Internal pulls off for pin groups 16, 17 and 20 (SYSCFG1 PUPD_ENA, read back on the
     * unit): default pulls would hold the key columns [untested without]. */
    REG32(SYSCFG1_PUPD_ENA) &= ~(1u << 16 | 1u << 17 | 1u << 20);
    REG32(PAIR_OUT(2)) = (REG32(PAIR_OUT(2)) & 0xFFFFu) | 0x8000u << 16;
    REG32(PAIR_DIR(2)) = (REG32(PAIR_DIR(2)) & 0xFFFFu) | 0x00FFu << 16;
    REG32(PAIR_OUT(1)) &= 0x0FFF0000u;      /* key and button rows low */
    REG32(PAIR_DIR(1)) = 0x0FFFu << 16;     /* bank 2 out; bank 3 as above */
    power_init();
}

/* Power (measured on the unit):
 * - Start-up: GP4[12] and GP4[15] outputs; GP4[12] high (the power-hold line: low switches
 *   the unit off), GP4[15] high only while GP4[11] is low.
 * - Shutdown, on a long press of the power button: LEDs off, bank 5 = 0, backlight off,
 *   100 ms, then GP4[12] and GP4[15] low.
 * - GP4[11]/GP4[15] are presumably jack detect and the speaker amplifier [guess].
 * - The power button is GP4[13], active low. */
#define PWR_HOLD        (1u << 12)          /* pair 2 = banks 4/5; GP4[n] is bit n */
#define PWR_GP4_15      (1u << 15)
#define PWR_GP4_11      (1u << 11)
#define PWR_BUTTON      (1u << 13)

static void power_init(void)
{
    unsigned hi15 = !(REG32(PAIR_IN(2)) & PWR_GP4_11);
    REG32(PAIR_DIR(2)) &= ~(PWR_HOLD | PWR_GP4_15);
    REG32(PAIR_OUT(2)) = (REG32(PAIR_OUT(2)) & ~PWR_GP4_15) | PWR_HOLD | hi15 << 15;
}

static void fill(unsigned x0, unsigned y0, unsigned w, unsigned h, uint16_t c);

/* Shut down: LEDs, backlight, then the power-hold line. If the unit is still running 2 s after the button is let
 * go (something else holds the power up), show a red square and carry on. */
static volatile unsigned power_off_busy;    /* rescue.h's interrupt leaves it alone meanwhile */

static void (*power_off_hook)(void);        /* the app's last word; it may poll the button */
static void backlight_on(unsigned duty);   /* below */

static void power_off(void)
{
    if (power_off_busy)                     /* still held, from a write the hook began */
        return;
    power_off_busy = 1;
    if (power_off_hook)
        power_off_hook();
    fill(0, 0, W, H, C_BLACK);
    REG32(PAIR_OUT(2)) |= 0xFF00u << 16;    /* LEDs GP5[8..15] off (active low) */
    backlight_on(0);
    delay_ms(100);
    REG32(PAIR_OUT(2)) &= ~(PWR_HOLD | PWR_GP4_15);
    while (!(REG32(PAIR_IN(2)) & PWR_BUTTON))
        ;
    delay_ms(2000);
    power_init();
    backlight_on(127);
    fill(8, 8, 30, 30, C_RED);
    power_off_busy = 0;
}

/* Call often: follows GP4[11] with GP4[15] (re-driven when GP4[11] changes; presumably jack detect and the speaker amplifier
 * enable [guess]: on the unit headphone and line out play, the speaker did not while this
 * was only set at start-up), and powers off once the power button has been held for 1 s. */
static int power_gp4_15 = -1;               /* -1 follow GP4[11]; 0 or 1 hold it (usbhost.h) */
static unsigned power_menu_request;         /* set by three quick clicks; reload.h acts on it */

static void power_poll(void)
{
    static unsigned t0, held, clicks, t_first;
    uint32_t in = REG32(PAIR_IN(2));
    wd_kick();                              /* watchdog.h: nothing unless an app started it */
    unsigned want15 = power_gp4_15 < 0 ? !(in & PWR_GP4_11) : power_gp4_15;
    if (!(REG32(PAIR_OUT(2)) & PWR_GP4_15) != !want15)
        REG32(PAIR_OUT(2)) = (REG32(PAIR_OUT(2)) & ~PWR_GP4_15) | want15 << 15;
    if (clicks && TSCL - t_first > 1500u * CYCLES_PER_MS)
        clicks = 0;                         /* three clicks must come within 1.5 s */
    if (in & PWR_BUTTON) {
        if (held && TSCL - t0 < 500u * CYCLES_PER_MS && TSCL - t0 > 20u * CYCLES_PER_MS) {
            if (clicks++ == 0)              /* a click: pressed 20-500 ms */
                t_first = t0;
            if (clicks == 3) {
                clicks = 0;
                power_menu_request = 1;
            }
        }
        held = 0;
    } else if (!held) {
        held = 1;
        t0 = TSCL;
    } else if (TSCL - t0 > 1000u * CYCLES_PER_MS) {
        held = 0;
        power_off();
    }
}

/* The backlight (the C6748 TRM's eHRPWM chapter; the register state read back on the unit
 * with lab's peek, 2026-11-08): eHRPWM1 on in PSC1, EPWM1A/B on PINMUX5[7:0], TBCLKSYNC, the time base at
 * 186 MHz / 10 = 18.6 MHz, period 255 (72.7 kHz), CMPA = CMPB = duty, each output set at the
 * compare and cleared at the period (AQCTL 0x0224): the light is on while the output is low,
 * so duty is the brightness, 0 off. The first try (2026-10-28) set at zero and cleared at the
 * compare, with shadowed compares: the screen stayed dark. */
static void backlight_on(unsigned duty)
{
    psc1_enable(PSC1_EHRPWM);
    REG32(KICK0R) = 0x83E70B13;             /* unlock SYSCFG */
    REG32(KICK1R) = 0x95A4F1E0;
    REG32(PINMUX5) = (REG32(PINMUX5) & ~0xFFu) | 0x22;  /* EPWM1A/B */
    REG32(CFGCHIP1) |= 1u << 12;            /* TBCLKSYNC: the time bases run */
    REG16(PWM_TBPRD) = 255;
    REG16(PWM_CMPCTL) = 0x0053;             /* compares written at once, not shadowed */
    REG16(PWM_CMPA) = duty;
    REG16(PWM_CMPB) = duty;
    REG16(PWM_AQCTLA) = 0x0224;             /* set at the compare (up), clear at the period */
    REG16(PWM_AQCTLB) = 0x0224;
    REG16(PWM_TBCTL) = 0x0288;              /* up, HSPCLKDIV /10, period loaded at once */
}

static void backlight(unsigned duty)
{
    REG16(PWM_CMPA) = duty;
    REG16(PWM_CMPB) = duty;
}

#ifndef LAB
static void dcs_cmd(uint16_t c)  { REG32(LIDD_CS0_ADDR) = c; }
static void dcs_data(uint16_t d) { REG32(LIDD_CS0_DATA) = d; }
#else
#include "lcd_shadow.h"                 /* LAB: a copy of the screen in RAM */
#endif

static void lcd_init(void)
{
    psc1_enable(PSC1_LCDC);
    psc1_enable(PSC1_GPIO);
    /* pin multiplexing is left as the bootloader set it */
    REG32(GPIO_DIR) &= ~LCD_RESET;          /* output */
    REG32(GPIO_CLR) = LCD_RESET;            /* reset asserted */
    REG32(LCD_CTRL) = 12 << 8;              /* LIDD mode, MCLK = 186 MHz / 12 */
    REG32(LIDD_CTRL) = 3;                   /* asynchronous MPU80 (8080) */
    REG32(LIDD_CS0_CONF) = 0x00220045;      /* strobe timing, read back on the unit */
    delay_ms(10);
    REG32(GPIO_SET) = LCD_RESET;            /* reset released */
    delay_ms(1);
    dcs_cmd(0x11);                          /* sleep out */
    delay_ms(120);
    dcs_cmd(0x36); dcs_data(0x0040);        /* MADCTL: MX (the panel's orientation) */
    dcs_cmd(0x3A); dcs_data(0x5555);        /* COLMOD: 16 bpp */
    dcs_cmd(0x29);                          /* display on */
}

/* Set the panel's write window (column/page address set) and start RAMWR. The panel keeps
 * the window, so a full-frame write must set it back to the whole panel first: on the unit
 * a frame written after a small fill() wrapped round inside the small window. */
static void lcd_dma_wait(void);

static void lcd_window(unsigned x0, unsigned y0, unsigned w, unsigned h)
{
    lcd_dma_wait();                         /* the panel's bus is the DMA's until it is done */
    dcs_cmd(0x2A); dcs_data(x0 >> 8); dcs_data(x0 & 0xFF); dcs_data((x0 + w - 1) >> 8); dcs_data((x0 + w - 1) & 0xFF);
    dcs_cmd(0x2B); dcs_data(y0 >> 8); dcs_data(y0 & 0xFF); dcs_data((y0 + h - 1) >> 8); dcs_data((y0 + h - 1) & 0xFF);
    dcs_cmd(0x2C);
}

/* The LCD controller's own DMA (website/docs/hardware.md, "Frame transfer"; the TRM's LCDC chapter): a rectangle of pixels from RAM to the panel while the CPU does something
 * else. lcd_dma() starts it and returns; the next lcd_window() (any drawing) waits for it.
 * The pixels are the panel's (BGR565), row after row, w * h of them, 4-byte aligned; they
 * must not change until lcd_dma_busy() says 0. The bus runs as fast either way (about
 * 0.27 us a pixel): what DMA saves is the CPU's time.
 * Poll lcd_dma_busy() often while one runs (every millisecond or so): it turns DMA_EN off at
 * the frame's end (EOF0), and until then the controller sends the same pixels again. Unpolled
 * for a whole emulated frame, the next start waited ~11 ms for that second pass. */
#define LCD_STAT        (LCDC + 0x08)       /* bit 8 EOF0, bit 0 DONE; written 1 to clear */
#define LCDDMA_CTRL     (LCDC + 0x40)
#define LCDDMA_FB0_BASE (LCDC + 0x44)
#define LCDDMA_FB0_CEIL (LCDC + 0x48)       /* the last halfword's address */
#define LIDD_DMA_EN     (1u << 8)
#define LCD_L2WBAR      0x01844000          /* L2 write-back by address (also L1D) */
#define LCD_L2WWC       0x01844004

#ifdef LAB
#include <string.h>
#endif
static volatile unsigned lcd_dma_on;

static uint32_t lcd_dma_t0;                 /* when it started (TSCL) */
static uint32_t lcd_dma_ctrl = 0x44;        /* LCDDMA_CTRL: 16-word bursts, single frame */
static unsigned lcd_dma_stuck;              /* transfers that ran over 500 ms (none should) */
static uint32_t lcd_dma_stuck_stat, lcd_dma_stuck_lidd;   /* LCD_STAT, LIDD_CTRL then */

/* Is a transfer still running? The TRM's LIDD DMA steps, without a busy wait: running until
 * EOF0 (the frame read), then the DMA off and draining until DONE; only then may anything else
 * reach the panel's bus (a transfer started before DONE wedged the controller, 2026-11-14).
 * Over 500 ms it is recorded and let go, so a fault can't hang the app. */
static unsigned lcd_dma_busy(void)
{
    if (!lcd_dma_on)
        return 0;
    if (lcd_dma_on == 1 && (REG32(LCD_STAT) & 0x100)) {     /* EOF0 */
        REG32(LIDD_CTRL) &= ~LIDD_DMA_EN;
        lcd_dma_on = 2;
    }
    if (lcd_dma_on == 2 && (REG32(LCD_STAT) & 1)) {          /* DONE */
        lcd_dma_on = 0;
        return 0;
    }
    if (TSCL - lcd_dma_t0 > 500u * 372000u) {
        lcd_dma_stuck++;
        lcd_dma_stuck_stat = REG32(LCD_STAT), lcd_dma_stuck_lidd = REG32(LIDD_CTRL);
        REG32(LIDD_CTRL) &= ~LIDD_DMA_EN;
        lcd_dma_on = 0;
        return 0;
    }
    return 1;
}

static void lcd_dma_wait(void)
{
    while (lcd_dma_busy())
        ;
}

static void lcd_dma(const uint16_t *px, unsigned x, unsigned y, unsigned w, unsigned h)
{
    unsigned bytes = w * h * 2;
    lcd_window(x, y, w, h);                 /* waits for the last; RAMWR */
#ifdef LAB
    {                                       /* the copy for screenshots, as dcs_data would */
        unsigned r;
        for (r = 0; r < h && y + r < H; r++) {
            memcpy(&lcd_shadow[(y + r) * W + x], px + r * w, (x + w <= W ? w : W - x) * 2);
            lcd_mark(y + r);
        }
        lcd_cmd = 0;
    }
#endif
    REG32(LCD_L2WBAR) = (uint32_t)px;       /* the pixels from the cache to RAM, for the DMA */
    REG32(LCD_L2WWC) = (bytes + 3) / 4;
    while (REG32(LCD_L2WWC))
        ;
    REG32(LCD_STAT) = 0x101;                /* the last transfer's EOF0 and DONE off */
    REG32(LCDDMA_CTRL) = lcd_dma_ctrl;
    REG32(LCDDMA_FB0_BASE) = (uint32_t)px;
    REG32(LCDDMA_FB0_CEIL) = (uint32_t)px + bytes - 2;
    lcd_dma_on = 1;
    lcd_dma_t0 = TSCL;
    REG32(LIDD_CTRL) |= LIDD_DMA_EN;
}

/* Fill a rectangle directly on the panel. */
static void fill(unsigned x0, unsigned y0, unsigned w, unsigned h, uint16_t c)
{
    unsigned x, y;
    lcd_window(x0, y0, w, h);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            dcs_data(c);
}
