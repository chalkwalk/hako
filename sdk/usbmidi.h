/* SPDX-License-Identifier: MIT */
/* USB MIDI 1.0 device on top of usbdev.h: one MIDI IN and one MIDI OUT port (cable 0), as in
 * the class spec's Appendix B example. Include after lcd.h; it includes usbdev.h.
 *
 * With USB_MSC defined first, the device is also a USB disk (a third interface, bulk-only
 * mass storage on EP2; usbmsc.h, included after spiflash_wr.h, serves it).
 *
 * The IDs are pid.codes' test pair, 1209:0001, for private testing only. */

static const uint8_t usb_device_desc[18] = {
    18, 1, 0x10, 0x01,                      /* USB 1.1: full speed, no device qualifier */
    0, 0, 0, 64,                            /* class in the interfaces; EP0 64 bytes */
    0x09, 0x12, 0x01, 0x00,                 /* VID 0x1209, PID 0x0001 */
    0x00, 0x01, 1, 2, 3, 1,                 /* bcdDevice 1.00, strings, 1 configuration */
};

static const uint8_t usb_config_desc[] = {
#ifdef USB_MSC
    9, 2, 124, 0, 3, 1, 0, 0xC0, 0,         /* 124 bytes, 3 interfaces, self-powered */
#else
    9, 2, 101, 0, 2, 1, 0, 0xC0, 0,         /* 101 bytes, 2 interfaces, self-powered */
#endif
    /* Audio control interface (required, empty) */
    9, 4, 0, 0, 0, 1, 1, 0, 0,
    9, 0x24, 1, 0x00, 0x01, 9, 0, 1, 1,     /* AC header, 1 streaming interface: 1 */
    /* MIDI streaming interface */
    9, 4, 1, 0, 2, 1, 3, 0, 0,
    7, 0x24, 1, 0x00, 0x01, 65, 0,          /* MS header, 65 bytes of class descriptors */
    6, 0x24, 2, 1, 1, 0,                    /* MIDI IN jack 1, embedded (host -> us) */
    6, 0x24, 2, 2, 2, 0,                    /* MIDI IN jack 2, external */
    9, 0x24, 3, 1, 3, 1, 2, 1, 0,           /* MIDI OUT jack 3, embedded (us -> host), from 2 */
    9, 0x24, 3, 2, 4, 1, 1, 1, 0,           /* MIDI OUT jack 4, external, from 1 */
    9, 5, 0x01, 2, 64, 0, 0, 0, 0,          /* EP1 OUT, bulk, 64 */
    5, 0x25, 1, 1, 1,                       /* to embedded IN jack 1 */
    9, 5, 0x81, 2, 64, 0, 0, 0, 0,          /* EP1 IN, bulk, 64 */
    5, 0x25, 1, 1, 3,                       /* from embedded OUT jack 3 */
#ifdef USB_MSC
    /* Mass storage: SCSI transparent command set, bulk-only transport */
    9, 4, 2, 0, 2, 8, 6, 0x50, 0,
    7, 5, 0x02, 2, 64, 0, 0,                /* EP2 OUT, bulk, 64 */
    7, 5, 0x82, 2, 64, 0, 0,                /* EP2 IN, bulk, 64 */
#endif
};
static const unsigned usb_config_len = sizeof usb_config_desc;

static const uint8_t usb_str0[] = { 4, 3, 0x09, 0x04 };    /* English (US) */
static const uint8_t usb_str1[] = { 18, 3, 'H', 0, 'o', 0, 'm', 0, 'e', 0, 'b', 0, 'r', 0, 'e', 0, 'w', 0 };
static const uint8_t usb_str2[] = { 22, 3, 'E', 0, 'L', 0, 'Z', 0, '_', 0, '1', 0, ' ', 0, 'a', 0,
                                    'p', 0, 'p', 0, 's', 0 };
static const uint8_t usb_str3[] = { 26, 3, '0', 0, '0', 0, '0', 0, '0', 0, '0', 0, '0', 0, '0', 0,
                                    '0', 0, '0', 0, '0', 0, '0', 0, '1', 0 };  /* serial (MSC wants one) */
static const uint8_t *const usb_strings[] = { usb_str0, usb_str1, usb_str2, usb_str3 };
static const unsigned usb_nstrings = 4;

#include "usbdev.h"

/* MIDI from the host: 4-byte event packets (cable/CIN, then up to 3 MIDI bytes) */
static uint8_t midi_rx[64];
static unsigned midi_rx_len, midi_rx_pos;
static unsigned midi_sysex_bulk;            /* the hook is taking a long message for itself: don't
                                             * hand it to the app a packet at a time (reload.h) */
#define MIDI_BULK_PACKETS 128               /* at most these at a go, a block's time being short */
static void (*midi_sysex_hook)(const uint8_t *p, unsigned n);  /* sees SysEx pieces too (reload.h) */

/* The next MIDI message from the host into m[3]; returns its length (1-3), 0 if none. SysEx
 * comes as its 3-byte pieces. */
static unsigned midi_reads;                 /* calls to midi_read: sdk/app.h reads for an app that doesn't */
#ifdef APP_USB_DUAL
/* A dual-role app (app.h) whose port is the host's: the same calls reach the USB-MIDI device
 * on it (usbhost.h), so the app's MIDI goes wherever the cable does. */
static unsigned usbh_midi_read(uint8_t *m);
static void usbh_midi_send(uint8_t status, uint8_t d1, uint8_t d2);
static void usbh_midi_flush(void);
#endif

static unsigned midi_read(uint8_t *m)
{
    static const uint8_t cin_len[16] = { 0, 0, 2, 3, 3, 1, 2, 3, 3, 3, 3, 3, 2, 2, 3, 1 };
    unsigned bulk = 0;
    midi_reads++;
#ifdef APP_USB_DUAL
    if (usbh_host_role)
        return usbh_midi_read(m);
#endif
    for (;;) {
        if (midi_rx_pos + 4 > midi_rx_len) {
            midi_rx_len = usb_ep1_read(midi_rx);
            midi_rx_pos = 0;
            if (midi_rx_len < 4)
                return 0;
        }
        {
            const uint8_t *p = midi_rx + midi_rx_pos;
            unsigned n = cin_len[p[0] & 15];
            midi_rx_pos += 4;
            if (n && (p[0] & 15) >= 4 && (p[0] & 15) <= 7 && midi_sysex_hook)
                midi_sysex_hook(p + 1, n);
            if (n && midi_sysex_bulk && ++bulk < MIDI_BULK_PACKETS)
                continue;
            if (n) {
                m[0] = p[1];
                m[1] = p[2];
                m[2] = p[3];
                return n;
            }
        }
    }
}

/* A long message for the hook comes a USB packet at a time, and the app's loop takes one a block:
 * 30 KB/s. While one is coming, the time between blocks reads on too. (A note arriving just then
 * is lost: this is for a transfer, not for playing through one.) */
static void midi_bulk_idle(void)
{
    uint8_t m[3];
    unsigned k;
    for (k = 0; midi_sysex_bulk && k < 8 && midi_read(m); k++)
        ;
}

/* MIDI to the host, collected into one packet per call to midi_flush() */
static uint8_t midi_tx[64];
static unsigned midi_tx_len;

/* Queue a channel message (status with its channel, two data bytes). 0 if the packet is full. */
static int midi_send(uint8_t status, uint8_t d1, uint8_t d2)
{
#ifdef APP_USB_DUAL
    if (usbh_host_role) {
        usbh_midi_send(status, d1, d2);
        return 1;
    }
#endif
    if (midi_tx_len + 4 > sizeof midi_tx)
        return 0;
    /* cable 0, CIN = the status' high nibble, but system common's by its length: Song
     * Position 3 bytes (CIN 3), MTC quarter frame and Song Select 2 (CIN 2) */
    midi_tx[midi_tx_len++] = status == 0xF2 ? 3 : status == 0xF1 || status == 0xF3 ? 2 : status >> 4;
    midi_tx[midi_tx_len++] = status;
    midi_tx[midi_tx_len++] = d1;
    midi_tx[midi_tx_len++] = d2;
    return 1;
}

/* Queue a whole SysEx message (F0 ... F7, n bytes) as 3-byte pieces. 0 if it does not fit. */
static int midi_send_sysex(const uint8_t *p, unsigned n)
{
    if (midi_tx_len + 4 * ((n + 2) / 3) > sizeof midi_tx)
        return 0;
    while (n) {
        unsigned k = n < 3 ? n : 3, i;
        midi_tx[midi_tx_len] = n <= 3 ? 4 + k : 4;     /* CIN 4 start/continue, 5-7 end */
        for (i = 0; i < 3; i++)
            midi_tx[midi_tx_len + 1 + i] = i < k ? p[i] : 0;
        midi_tx_len += 4;
        p += k;
        n -= k;
    }
    return 1;
}

/* Send what is queued, if the endpoint is free; keeps it queued otherwise. */
static void midi_flush(void)
{
#ifdef APP_USB_DUAL
    if (usbh_host_role) {
        midi_tx_len = 0;                    /* what was queued for the computer: gone with it */
        usbh_midi_flush();
        return;
    }
#endif
    if (midi_tx_len && usb_ep1_write(midi_tx, midi_tx_len))
        midi_tx_len = 0;
    else if (!usb.config)
        midi_tx_len = 0;                    /* nobody listening */
}
