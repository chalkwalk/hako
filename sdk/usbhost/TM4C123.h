/* SPDX-License-Identifier: MIT */
/* The C6748's USB0 for TinyUSB's MUSB host driver (sdk/ext/tinyusb/.../hcd_musb.c).
 *
 * That driver is written for TI's TM4C123, whose USB controller is the same Mentor MUSB
 * core as the C6748's USB0 (multipoint, dynamic FIFO, 4 KB of FIFO RAM). It names the
 * registers through the TM4C's CMSIS header, so this file stands in for "TM4C123.h": the
 * register block with the TM4C names at the core's offsets (the core is at 0x01E00400,
 * after the C6748's wrapper), the TM4C bit names mapped onto musb_type.h's, and the few
 * CMSIS helpers the driver uses. The C6748 has 4 endpoints besides EP0, not 7.
 *
 * Interrupt status: on the C6748 the core's interrupt flags are read and cleared in the
 * wrapper (INTSRCR / INTCLRR), as TI's StarterWare and Linux da8xx do; hcd_musb.c is
 * patched to take them from MUSB_HCD_INT_STATUS (see sdk/ext/README.md). Nothing here uses
 * interrupts: usbhost.c calls hcd_int_handler() from its poll. */

#ifndef ELZ_TM4C123_SHIM_H
#define ELZ_TM4C123_SHIM_H

#include <stdint.h>
#include "../cc.h"

#define HCD_ATTR_ENDPOINT_MAX   5           /* EP0 and EP1-4 */
#define MUSB_HW_PACKED                      /* aligned register blocks: 16-bit access */

typedef struct {
    volatile uint8_t  FADDR;                /* 0x00 */
    volatile uint8_t  POWER;                /* 0x01 */
    volatile uint16_t TXIS;                 /* 0x02 */
    volatile uint16_t RXIS;                 /* 0x04 */
    volatile uint16_t TXIE;                 /* 0x06 */
    volatile uint16_t RXIE;                 /* 0x08 */
    volatile uint8_t  IS;                   /* 0x0A */
    volatile uint8_t  IE;                   /* 0x0B */
    volatile uint16_t FRAME;                /* 0x0C */
    volatile uint8_t  EPIDX;                /* 0x0E */
    volatile uint8_t  TEST;                 /* 0x0F */
    volatile uint8_t  rsv10[0x10];          /* 0x10: the indexed registers */
    volatile uint32_t FIFO0;                /* 0x20, then one word per endpoint */
    volatile uint32_t FIFO1_4[4];
    volatile uint8_t  rsv34[0x2C];
    volatile uint8_t  DEVCTL;               /* 0x60 */
    volatile uint8_t  rsv61;
    volatile uint8_t  TXFIFOSZ;             /* 0x62, indexed */
    volatile uint8_t  RXFIFOSZ;             /* 0x63, indexed */
    volatile uint16_t TXFIFOADD;            /* 0x64, indexed, 8-byte units */
    volatile uint16_t RXFIFOADD;            /* 0x66 */
    volatile uint8_t  rsv68[0x18];
    volatile uint8_t  TXFUNCADDR0;          /* 0x80: per-endpoint target addresses, 8 bytes each */
    volatile uint8_t  rsv81;
    volatile uint8_t  TXHUBADDR0;           /* 0x82 */
    volatile uint8_t  TXHUBPORT0;           /* 0x83 */
    volatile uint8_t  rsv84[0x7E];
    volatile uint8_t  CSRL0;                /* 0x102 */
    volatile uint8_t  CSRH0;                /* 0x103 */
    volatile uint8_t  rsv104[4];
    volatile uint16_t COUNT0;               /* 0x108 */
    volatile uint8_t  TYPE0;                /* 0x10A */
    volatile uint8_t  NAKLMT;               /* 0x10B */
    volatile uint8_t  rsv10c[4];
    volatile uint16_t TXMAXP1;              /* 0x110: endpoint 1's block, then 2-4 every 16 bytes */
} USB0_Type;

#define USB0_BASE       0x01E00400u
#define USB0            ((USB0_Type *)USB0_BASE)
#define USB0_IRQn       0

/* The wrapper: raw interrupt sources (TX EP0-4 in bits 0-4, RX EP1-4 in 9-12, the core's
 * USB interrupts in 16-23) and their clear register. */
#define ELZ_USB_INTSRCR (*(volatile uint32_t *)0x01E00020)
#define ELZ_USB_INTCLRR (*(volatile uint32_t *)0x01E00028)
#define MUSB_HCD_INT_STATUS(is, txis, rxis) do {                \
        uint32_t src_ = ELZ_USB_INTSRCR;                        \
        ELZ_USB_INTCLRR = src_;                                 \
        (is) = (src_ >> 16) & 0xFF;                             \
        (txis) = src_ & 0x1F;                                   \
        (rxis) = (src_ >> 8) & 0x1E;                            \
    } while (0)

/* CMSIS stand-ins: nothing is interrupt driven */
#define NVIC_ClearPendingIRQ(n)     ((void)(n))
#define NVIC_EnableIRQ(n)           ((void)(n))
#define NVIC_DisableIRQ(n)          ((void)(n))
#define NVIC_GetEnableIRQ(n)        ((void)(n), 0u)
#define SystemCoreClock             372000000u
#define __NOP()                     _nop()
#define __CLZ(x)                    __builtin_clz(x)

static inline void _nop(void) { __asm__ volatile ("nop"); }

/* TivaWare's bit names, as musb_type.h has them */
#define USB_CSRH0_FLUSH         MUSB_CSRH0_FLUSH
#define USB_CSRL0_ERROR         MUSB_CSRL0_ERROR
#define USB_CSRL0_NAKTO         MUSB_CSRL0_NAKTO
#define USB_CSRL0_REQPKT        MUSB_CSRL0_REQPKT
#define USB_CSRL0_RXRDY         MUSB_CSRL0_RXRDY
#define USB_CSRL0_SETUP         MUSB_CSRL0_SETUP
#define USB_CSRL0_STALLED       MUSB_CSRL0_STALLED
#define USB_CSRL0_STATUS        MUSB_CSRL0_STATUS
#define USB_CSRL0_TXRDY         MUSB_CSRL0_TXRDY
#define USB_DEVCTL_FSDEV        MUSB_DEVCTL_FSDEV
#define USB_DEVCTL_HOST         MUSB_DEVCTL_HOST
#define USB_DEVCTL_LSDEV        MUSB_DEVCTL_LSDEV
#define USB_DEVCTL_SESSION      MUSB_DEVCTL_SESSION
#define USB_IE_BABBLE           MUSB_IE_BABBLE
#define USB_IE_CONN             MUSB_IE_CONN
#define USB_IE_DISCON           MUSB_IE_DISCON
#define USB_IE_RESUME           MUSB_IE_RESUME
#define USB_IS_BABBLE           MUSB_IS_BABBLE
#define USB_IS_CONN             MUSB_IS_CONN
#define USB_IS_DISCON           MUSB_IS_DISCON
#define USB_IS_RESUME           MUSB_IS_RESUME
#define USB_POWER_HSENAB        MUSB_POWER_HSENAB
#define USB_POWER_HSMODE        MUSB_POWER_HSMODE
#define USB_POWER_RESET         MUSB_POWER_RESET
#define USB_RXCSRL1_CLRDT       MUSB_RXCSRL1_CLRDT
#define USB_RXCSRL1_ERROR       MUSB_RXCSRL1_ERROR
#define USB_RXCSRL1_FLUSH       MUSB_RXCSRL1_FLUSH
#define USB_RXCSRL1_REQPKT      MUSB_RXCSRL1_REQPKT
#define USB_RXCSRL1_RXRDY       MUSB_RXCSRL1_RXRDY
#define USB_RXCSRL1_STALLED     MUSB_RXCSRL1_STALLED
#define USB_TXCSRL1_CLRDT       MUSB_TXCSRL1_CLRDT
#define USB_TXCSRL1_ERROR       MUSB_TXCSRL1_ERROR
#define USB_TXCSRL1_FLUSH       MUSB_TXCSRL1_FLUSH
#define USB_TXCSRL1_STALLED     MUSB_TXCSRL1_STALLED
#define USB_TXCSRL1_TXRDY       MUSB_TXCSRL1_TXRDY
#define USB_TXTYPE1_PROTO_BULK  MUSB_TXTYPE1_PROTO_BULK
#define USB_TXTYPE1_PROTO_INT   MUSB_TXTYPE1_PROTO_INT
#define USB_TXTYPE1_PROTO_ISOC  MUSB_TXTYPE1_PROTO_ISOC
#define USB_TXTYPE1_SPEED_FULL  MUSB_TXTYPE1_SPEED_FULL
#define USB_TXTYPE1_SPEED_HIGH  MUSB_TXTYPE1_SPEED_HIGH
#define USB_TXTYPE1_SPEED_LOW   MUSB_TXTYPE1_SPEED_LOW
#define USB_TYPE0_SPEED_FULL    MUSB_TYPE0_SPEED_FULL
#define USB_TYPE0_SPEED_HIGH    MUSB_TYPE0_SPEED_HIGH
#define USB_TYPE0_SPEED_LOW     MUSB_TYPE0_SPEED_LOW
#define USB_TXFIFOSZ_DPB        0x10
#define USB_TXFIFOSZ_SIZE_M     0x0F
#define USB_RXFIFOSZ_DPB        0x10
#define USB_RXFIFOSZ_SIZE_M     0x0F
#define USB_TXIE_EP0            0x0001

#endif
