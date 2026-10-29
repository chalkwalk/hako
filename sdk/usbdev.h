/* SPDX-License-Identifier: MIT */
/* A polled USB full-speed device on USB0 (the Mentor MUSB core in the C6748's USB 2.0 OTG
 * module), for the standalone apps: EP0 control plus one bulk OUT and one bulk IN endpoint
 * (EP1, 64 bytes each). Include after lcd.h and the descriptors (usb_device_desc,
 * usb_config_desc, usb_strings; usbmidi.h has a set), and call usb_poll() at least once a
 * millisecond.
 *
 * The PHY set-up follows TI's StarterWare USB0 sequence: CFGCHIP2 = 0x972 (24 MHz reference
 * from AUXCLK, PHY PLL on, VBUS and session detection on), then the PHY out of reset and
 * power-down, then a wait for its clock (CFGCHIP2 bit 17); POWER.HSENAB cleared: full speed
 * only. The OTG mode is forced to device (CFGCHIP2 bits 14:13 = 2). Register map: TI SPRUH77
 * (USB OTG), the C6748 TRM (CFGCHIP2) and the MUSB core. */

#define USB0            0x01E00000
#define USB_CTRLR       (USB0 + 0x04)       /* wrapper: bit 0 resets the controller */
#define USB_INTSRCR     (USB0 + 0x20)       /* wrapper: raw interrupt sources */
#define USB_INTCLRR     (USB0 + 0x28)
#define USB_FADDR       (USB0 + 0x400)      /* the MUSB core, 8 and 16-bit registers */
#define USB_POWER       (USB0 + 0x401)
#define USB_INTRUSB     (USB0 + 0x40A)
#define USB_INDEX       (USB0 + 0x40E)
#define USB_TXMAXP      (USB0 + 0x410)      /* indexed by USB_INDEX */
#define USB_CSR0        (USB0 + 0x412)      /* = TXCSR for endpoints 1-15 */
#define USB_RXMAXP      (USB0 + 0x414)
#define USB_RXCSR       (USB0 + 0x416)
#define USB_COUNT       (USB0 + 0x418)      /* COUNT0 / RXCOUNT */
#define USB_FIFO(n)     (USB0 + 0x420 + 4 * (n))
#define USB_DEVCTL      (USB0 + 0x460)
#define USB_TXFIFOSZ    (USB0 + 0x462)
#define USB_RXFIFOSZ    (USB0 + 0x463)
#define USB_TXFIFOADDR  (USB0 + 0x464)
#define USB_RXFIFOADDR  (USB0 + 0x466)

/* Core register access; tests/host defines these to drive an emulated core instead */
#ifndef USB_R8
#define USB_R8(a)       (*(volatile uint8_t *)(a))
#define USB_R16(a)      (*(volatile uint16_t *)(a))
#define USB_R32(a)      (*(volatile uint32_t *)(a))
#define USB_W8(a, v)    (*(volatile uint8_t *)(a) = (v))
#define USB_W16(a, v)   (*(volatile uint16_t *)(a) = (v))
#define USB_W32(a, v)   (*(volatile uint32_t *)(a) = (v))
#endif

#define POWER_SOFTCONN  0x40
#define INTRUSB_RESET   0x04
#define CSR0_RXPKTRDY   0x01
#define CSR0_TXPKTRDY   0x02
#define CSR0_SENTSTALL  0x04
#define CSR0_DATAEND    0x08
#define CSR0_SETUPEND   0x10
#define CSR0_SENDSTALL  0x20
#define CSR0_SERV_RX    0x40
#define CSR0_SERV_SETUPEND 0x80
#define TXCSR_TXPKTRDY  0x0001
#define TXCSR_FLUSH     0x0008
#define TXCSR_CLRTOG    0x0040
#define TXCSR_MODE_TX   0x2000
#define RXCSR_RXPKTRDY  0x0001
#define RXCSR_FLUSH     0x0010
#define RXCSR_CLRTOG    0x0080

#define CFGCHIP2        0x01C14184
#define CFGCHIP2_CLKGD  (1u << 17)
#define PSC1_BASE       0x01E27000
#define PSC1_USB0       1

/* Supplied by the app, defined before including this file: uint8_t usb_device_desc[18],
 * usb_config_desc[] and usb_config_len, usb_strings[] (each a string descriptor) and
 * usb_nstrings. */

/* State, for the app to show */
static struct {
    unsigned resets, setups, stalls, config, clock_ok;
    uint8_t addr, last_setup[8];
} usb;

static uint8_t usb_pending_addr;            /* SET_ADDRESS: applied after the status stage */

/* Bulk endpoints 1 (MIDI) and 2 (mass storage, if used), 64 bytes each way. FIFO RAM after
 * EP0's fixed 64 bytes, in 8-byte units: EP1 IN 64, OUT 128, EP2 IN 192, OUT 256. */
static void usb_ep_setup(unsigned ep)
{
    USB_W8(USB_INDEX, ep);
    USB_W8(USB_TXFIFOSZ, 3);                 /* 2^(3+3) = 64 bytes */
    USB_W16(USB_TXFIFOADDR, 128 * ep / 8 - 8);
    USB_W8(USB_RXFIFOSZ, 3);
    USB_W16(USB_RXFIFOADDR, 128 * ep / 8);
    USB_W16(USB_TXMAXP, 64);
    USB_W16(USB_RXMAXP, 64);
    USB_W16(USB_CSR0, TXCSR_MODE_TX | TXCSR_CLRTOG | TXCSR_FLUSH);
    USB_W16(USB_RXCSR, RXCSR_CLRTOG | RXCSR_FLUSH);
    USB_W8(USB_INDEX, 0);
}

static void usb_ep1_setup(void)
{
    usb_ep_setup(1);
#ifdef USB_MSC
    usb_ep_setup(2);
#endif
}

#ifdef USB_MSC
static int msc_class_request(const uint8_t *s);    /* usbmsc.h */
#endif

/* The OTG mode as a device: 2 forces it; a dual-role app (usbhost.h, APP_USB_DUAL) uses 0, the
 * ID pin's (floating: a B device), so that VBUS reads as it is: a computer's or not. */
#ifndef USB_DEV_OTGMODE
#define USB_DEV_OTGMODE 2u
#endif

/* Power, clock and PHY, then connect (SOFTCONN). Returns 0 if the PHY clock never came. */
static void usb_dev_start(void);

static int usb_init(void)
{
    unsigned t0;
    if ((REG32(PSC1_BASE + 0x800 + 4 * PSC1_USB0) & 0x3F) != 3) {
        REG32(PSC1_BASE + 0xA00 + 4 * PSC1_USB0) = (REG32(PSC1_BASE + 0xA00 + 4 * PSC1_USB0) & ~0x1Fu) | 3;
        REG32(PSC1_BASE + 0x120) = 1;
        while (REG32(PSC1_BASE + 0x128) & 1)
            ;
    }
    REG32(0x01C14038) = 0x83E70B13;         /* KICK0R, KICK1R: unlock SYSCFG */
    REG32(0x01C1403C) = 0x95A4F1E0;
    REG32(CFGCHIP2) = 0x972 | 1u << 15;     /* StarterWare's value, PHY held in reset */
    delay_ms(1);
    REG32(CFGCHIP2) = (0x972 & ~(3u << 9)) | USB_DEV_OTGMODE << 13;   /* out of reset, powered, device */
    t0 = TSCL;
    while (!(REG32(CFGCHIP2) & CFGCHIP2_CLKGD))
        if (TSCL - t0 > 100 * CYCLES_PER_MS)
            return 0;
    usb.clock_ok = 1;
    usb_dev_start();
    return 1;
}

/* The controller as a device, the PHY left as it is: also a dual-role app's way back from
 * the host (usbhost.h), which must not stop the audio for the PHY's reset. */
static void usb_dev_start(void)
{
    unsigned t0;
    USB_W32(USB_CTRLR, 1);                   /* reset the controller */
    t0 = TSCL;
    while (USB_R32(USB_CTRLR) & 1)
        if (TSCL - t0 > 10 * CYCLES_PER_MS)
            break;
    USB_W8(USB_POWER, 0);                    /* full speed only (HSENAB clear), disconnected */
    USB_W8(USB_FADDR, 0);
    usb_ep1_setup();
    (void)USB_R8(USB_INTRUSB);
    USB_W32(USB_INTCLRR, 0xFFFFFFFF);
    USB_W8(USB_POWER, POWER_SOFTCONN);       /* D+ pull-up: the host sees the device */
}

static void usb_disconnect(void)
{
    USB_W8(USB_POWER, 0);
}

/* Send len bytes on EP0 as the data stage of an IN request, at most `want`, then the status. */
static void ep0_send(const uint8_t *p, unsigned len, unsigned want)
{
    unsigned n, i, t0;
    int zlp;
    if (len > want)
        len = want;
    zlp = len < want && len % 64 == 0;      /* a short total ending on a full packet */
    USB_W16(USB_CSR0, CSR0_SERV_RX);
    for (;;) {
        n = len > 64 ? 64 : len;
        for (i = 0; i < n; i++)
            USB_W8(USB_FIFO(0), *p++);
        len -= n;
        if (len == 0 && !(zlp && n == 64)) {
            USB_W16(USB_CSR0, CSR0_TXPKTRDY | CSR0_DATAEND);
            return;
        }
        USB_W16(USB_CSR0, CSR0_TXPKTRDY);
        t0 = TSCL;
        while (USB_R16(USB_CSR0) & CSR0_TXPKTRDY)     /* the host takes it within a frame */
            if (TSCL - t0 > 20 * CYCLES_PER_MS || USB_R16(USB_CSR0) & CSR0_SETUPEND)
                return;
        if (len == 0) {                     /* the zero-length packet */
            USB_W16(USB_CSR0, CSR0_TXPKTRDY | CSR0_DATAEND);
            return;
        }
    }
}

static void ep0_stall(void)
{
    USB_W16(USB_CSR0, CSR0_SERV_RX | CSR0_SENDSTALL);
    usb.stalls++;
}

static void ep0_ack(void)                   /* no data stage */
{
    USB_W16(USB_CSR0, CSR0_SERV_RX | CSR0_DATAEND);
}

static void ep0_setup(const uint8_t *s)
{
    static const uint8_t zero2[2];
    static uint8_t one[1];
    unsigned value = s[2] | s[3] << 8, length = s[6] | s[7] << 8;

    if ((s[0] & 0x60) != 0) {               /* class or vendor */
#ifdef USB_MSC
        if (msc_class_request(s))
            return;
#endif
        ep0_stall();
        return;
    }
    switch (s[1]) {
    case 6:                                 /* GET_DESCRIPTOR */
        switch (value >> 8) {
        case 1:
            ep0_send(usb_device_desc, 18, length);
            return;
        case 2:
            ep0_send(usb_config_desc, usb_config_len, length);
            return;
        case 3:
            if ((value & 0xFF) < usb_nstrings) {
                const uint8_t *d = usb_strings[value & 0xFF];
                ep0_send(d, d[0], length);
                return;
            }
            break;
        }
        ep0_stall();                        /* device qualifier etc.: full speed only */
        return;
    case 5: {                               /* SET_ADDRESS */
        unsigned t0;
        usb_pending_addr = value & 0x7F;
        ep0_ack();
        t0 = TSCL;                          /* the status IN comes at once, to address 0 */
        while (USB_R16(USB_CSR0) & CSR0_DATAEND && TSCL - t0 < CYCLES_PER_MS)
            ;
        usb.addr = usb_pending_addr;
        USB_W8(USB_FADDR, usb.addr);
        return;
    }
    case 9:                                 /* SET_CONFIGURATION */
        usb.config = value & 0xFF;
        usb_ep1_setup();
        ep0_ack();
        return;
    case 8:                                 /* GET_CONFIGURATION */
        one[0] = usb.config;
        ep0_send(one, 1, length);
        return;
    case 0:                                 /* GET_STATUS */
        ep0_send(zero2, 2, length);
        return;
    case 0x0A:                              /* GET_INTERFACE */
        ep0_send(zero2, 1, length);
        return;
    case 1:                                 /* CLEAR_FEATURE */
        if (s[0] == 0x02 && value == 0 && (s[4] & 0x0F) >= 1 && (s[4] & 0x0F) <= 2) {
            USB_W8(USB_INDEX, s[4] & 0x0F);  /* ENDPOINT_HALT: data toggle back to DATA0 */
            if (s[4] & 0x80)
                USB_W16(USB_CSR0, TXCSR_MODE_TX | TXCSR_CLRTOG);
            else
                USB_W16(USB_RXCSR, RXCSR_CLRTOG);
            USB_W8(USB_INDEX, 0);
        }
        ep0_ack();
        return;
    case 0x0B:                              /* SET_INTERFACE: only alternate 0 */
    case 3:                                 /* SET_FEATURE */
        ep0_ack();
        return;
    }
    ep0_stall();
}

/* Handle bus resets and EP0; call at least once a millisecond. */
static void usb_poll(void)
{
    unsigned csr, i;
    if (USB_R8(USB_INTRUSB) & INTRUSB_RESET || USB_R32(USB_INTSRCR) & INTRUSB_RESET << 16) {
        USB_W32(USB_INTCLRR, INTRUSB_RESET << 16);
        usb.resets++;
        usb.config = 0;
        usb.addr = 0;
        usb_ep1_setup();
    }
    USB_W8(USB_INDEX, 0);
    csr = USB_R16(USB_CSR0);
    if (csr & CSR0_SENTSTALL)
        USB_W16(USB_CSR0, 0);
    if (csr & CSR0_SETUPEND)
        USB_W16(USB_CSR0, CSR0_SERV_SETUPEND);
    if (csr & CSR0_RXPKTRDY && USB_R16(USB_COUNT) == 8) {
        for (i = 0; i < 8; i++)
            usb.last_setup[i] = USB_R8(USB_FIFO(0));
        usb.setups++;
        ep0_setup(usb.last_setup);
    } else if (csr & CSR0_RXPKTRDY)
        ep0_stall();                        /* an OUT data stage: not used */
}

/* Bulk OUT (ep 1 or 2): copy a received packet into dst (64 bytes); returns its length, 0
 * if none (a zero-length packet is taken and also returns 0). */
static unsigned usb_ep_read(unsigned ep, uint8_t *dst)
{
    unsigned n = 0, i;
    if (!usb.config)
        return 0;
    USB_W8(USB_INDEX, ep);
    if (USB_R16(USB_RXCSR) & RXCSR_RXPKTRDY) {
        n = USB_R16(USB_COUNT);
        if (n > 64)
            n = 64;
        for (i = 0; i < n; i++)
            dst[i] = USB_R8(USB_FIFO(ep));
        USB_W16(USB_RXCSR, 0);               /* RXPKTRDY clear: the FIFO is free again */
    }
    USB_W8(USB_INDEX, 0);
    return n;
}

/* Bulk IN (ep 1 or 2): queue a packet of up to 64 bytes; 0 if the last one has not gone yet. */
static int usb_ep_write(unsigned ep, const uint8_t *p, unsigned n)
{
    int ok = 0;
    unsigned i;
    if (!usb.config)
        return 0;
    USB_W8(USB_INDEX, ep);
    if (!(USB_R16(USB_CSR0) & TXCSR_TXPKTRDY)) {
        for (i = 0; i < n && i < 64; i++)
            USB_W8(USB_FIFO(ep), p[i]);
        USB_W16(USB_CSR0, TXCSR_MODE_TX | TXCSR_TXPKTRDY);
        ok = 1;
    }
    USB_W8(USB_INDEX, 0);
    return ok;
}

/* Bulk IN: 1 if a packet can be queued now. */
static int usb_ep_tx_free(unsigned ep)
{
    int free;
    if (!usb.config)
        return 0;
    USB_W8(USB_INDEX, ep);
    free = !(USB_R16(USB_CSR0) & TXCSR_TXPKTRDY);
    USB_W8(USB_INDEX, 0);
    return free;
}

static unsigned usb_ep1_read(uint8_t *dst)              { return usb_ep_read(1, dst); }
static int usb_ep1_write(const uint8_t *p, unsigned n)  { return usb_ep_write(1, p, n); }
