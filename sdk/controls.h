/* SPDX-License-Identifier: MIT */
/* Panel inputs and LEDs for the standalone apps, as events. Include after lcd.h (which sets
 * the pin mux, pulls and GPIO directions in board_init). Pins and maps: website/docs/hardware.md
 * ("Controls"), all confirmed on the unit (2026-10-28) unless marked.
 *
 * Call controls_scan() about once a millisecond. Each call reads the matrix row driven by the
 * previous call (so a row settles for a whole period), drives
 * the next of the 9 rows (5 key rows, then 4 button rows), and samples the encoders. A full
 * matrix scan therefore takes 9 calls. Then take the events with controls_event(). */

/* Event types */
enum { EV_KEY_DOWN = 1, EV_KEY_UP, EV_BTN_DOWN, EV_BTN_UP, EV_ENC };

/* Panel buttons: bit 4 × row + column of the button matrix */
enum {
    BTN_OSCILLATOR = 0, BTN_ARPSEQ = 1, BTN_MINUS = 2, BTN_MENU = 3,
    BTN_ENVELOPE = 4, BTN_PLUS = 6, BTN_DOWN = 7,
    BTN_FILTER = 8, BTN_SAVE = 10, BTN_UP = 11,
    BTN_EFFECTS = 12, BTN_TAP = 14, BTN_OK = 15,
};

/* Encoders, left to right: A/B on GP3[2 + 2n], GP3[3 + 2n] */
enum { ENC_TYPE, ENC_1, ENC_2, ENC_3, ENC_4, NENC };

/* LEDs: bit n = GP5[8 + n], active low. Bits 0-4 are the five mode LEDs: bit 1 is ENVELOPE
 * and bit 2 FILTER (on the unit, 2026-10-29), bit 0 presumably OSCILLATOR; bits 5 and 6 TAP
 * and "octave down" (which is which is [open]); bit 7 presumably "octave up" [guess]. */
#define LED_MODES       0x1Fu
#define LED_OSCILLATOR  (1u << 0)           /* [guess: lit with the OSC page, not reported] */
#define LED_ENVELOPE    (1u << 1)
#define LED_FILTER      (1u << 2)

struct event {
    uint8_t type;
    uint8_t id;                             /* key 0..39 (8 × row + column), button, encoder */
    int8_t delta;                           /* EV_ENC: +1 or -1 per detent (+1 clockwise, on the unit) */
};

#define KEY_ROW_BITS    0x1Fu               /* GP2[0..4]: pair 1 bits 0..4 */
#define BTN_ROW_BITS    0xF0000000u         /* GP3[12..15]: pair 1 bits 28..31 */
#define NEVENTS         64

static uint8_t keys_down[5];                /* column bits per key row, pressed = 1 */
static uint16_t buttons_down;               /* bit 4 × row + column */
/* A release is posted when the key has read up CTL_RELEASE samples running (a sample every
 * 9 ms): a contact that chatters, as a worn one does, reads down-up-down within that and is
 * one press. A press is posted at once, so notes start without delay; a release comes about
 * 18 ms late. Contact bounce is a few ms, and up to ~20 ms on worn rubber contacts; no hand
 * lifts and presses one key again that fast (the fastest tapping is a few presses a second,
 * tens of ms between a release and the next press). A press is never delayed or dropped. */
#define CTL_RELEASE     3
static uint8_t key_ups[40], btn_ups[16];    /* up samples running, while still posted down */
static unsigned scan_row;                   /* the row being driven: 0-4 keys, 5-8 buttons */
static uint32_t enc_prev;                   /* GP3[2..11] at the last sample */
static int8_t enc_acc[NENC];
static struct event ctl_ring[NEVENTS];
static unsigned ctl_head, ctl_tail;

static void (*controls_hook)(uint8_t type, uint8_t id, int8_t delta);   /* sees each event (lab.h) */

static void post(uint8_t type, uint8_t id, int8_t delta)
{
    unsigned next = (ctl_head + 1) % NEVENTS;
    if (controls_hook)
        controls_hook(type, id, delta);
    if (next == ctl_tail)
        return;                             /* full: drop */
    ctl_ring[ctl_head].type = type;
    ctl_ring[ctl_head].id = id;
    ctl_ring[ctl_head].delta = delta;
    ctl_head = next;
}

/* Take the next event; 0 if there is none. */
static int controls_event(struct event *e)
{
    if (ctl_tail == ctl_head)
        return 0;
    *e = ctl_ring[ctl_tail];
    ctl_tail = (ctl_tail + 1) % NEVENTS;
    return 1;
}

static void drive_scan_row(unsigned r)
{
    uint32_t out = REG32(PAIR_OUT(1)) & ~(KEY_ROW_BITS | BTN_ROW_BITS);
    REG32(PAIR_OUT(1)) = out | (r < 5 ? 1u << r : 1u << (28 + r - 5));
}

static void controls_init(void)
{
    scan_row = 0;
    drive_scan_row(0);
    enc_prev = REG32(PAIR_IN(1)) >> 18 & 0x3FF;
}

/* Quadrature: +1/-1 per valid Gray-code transition, 0 for none or an invalid jump; a 2-bit
 * history per encoder, 4 counts a detent (measured on the unit). */
static const int8_t quad[16] = { 0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0 };

/* Sample the encoders only. controls_scan does this too; call it more often than that if
 * there is time (an app waiting for audio can do it in the wait), so fast turns are not
 * missed. */
static void controls_encoders(void)
{
    unsigned n;
    uint32_t enc = REG32(PAIR_IN(1)) >> 18 & 0x3FF;     /* GP3[2..11] */
    if (enc == enc_prev)
        return;
    for (n = 0; n < NENC; n++) {
        unsigned s = (enc_prev >> 2 * n & 3) << 2 | (enc >> 2 * n & 3);
        enc_acc[n] += quad[s];
        if (enc_acc[n] >= 4 || enc_acc[n] <= -4) {
            int8_t d = enc_acc[n] > 0 ? 1 : -1;
            enc_acc[n] -= 4 * d;
            post(EV_ENC, n, d);
        }
    }
    enc_prev = enc;
}

static void controls_scan(void)
{
    unsigned c;

    /* the row driven last time has had a whole period to settle */
    if (scan_row < 5) {
        uint8_t cols = REG32(PAIR_IN(2)) >> 16 & 0xFF;
        for (c = 0; c < 8; c++) {
            unsigned id = 8 * scan_row + c, on = cols >> c & 1, was = keys_down[scan_row] >> c & 1;
            if (on) {
                key_ups[id] = 0;            /* down again within the window: never let go */
                if (!was)
                    post(EV_KEY_DOWN, id, 0), keys_down[scan_row] |= 1u << c;
            } else if (was && ++key_ups[id] >= CTL_RELEASE)
                post(EV_KEY_UP, id, 0), keys_down[scan_row] &= ~(1u << c), key_ups[id] = 0;
        }
    } else {
        unsigned r = scan_row - 5;
        uint16_t cols = (REG32(PAIR_IN(2)) & 0xF) << 4 * r;
        for (c = 4 * r; c < 4 * r + 4; c++) {
            unsigned on = cols >> c & 1, was = buttons_down >> c & 1;
            if (on) {
                btn_ups[c] = 0;
                if (!was)
                    post(EV_BTN_DOWN, c, 0), buttons_down |= 1u << c;
            } else if (was && ++btn_ups[c] >= CTL_RELEASE)
                post(EV_BTN_UP, c, 0), buttons_down &= ~(1u << c), btn_ups[c] = 0;
        }
    }
    scan_row = (scan_row + 1) % 9;
    drive_scan_row(scan_row);

    controls_encoders();
}

/* LEDs on for the bits set in mask (bit n = GP5[8 + n]). */
/* A key's pitch, in semitones from the lowest key: the keys are numbered by the matrix (8 x row
 * + column), not left to right. Columns 0-4 are the white keys (5 a column), 5-7 the black. */
static int key_semitone(unsigned k)
{
    static const uint8_t white[7] = { 0, 2, 4, 5, 7, 9, 11 };
    static const uint8_t black[5] = { 1, 3, 6, 8, 10 };
    unsigned r = k / 8, c = k % 8;
    if (c < 5) {
        unsigned i = 5 * c + r;
        return 12 * (i / 7) + white[i % 7];
    }
    c = 5 * (c - 5) + r;
    return 12 * (c / 5) + black[c % 5];
}

static void leds(unsigned mask)
{
    REG32(PAIR_OUT(2)) = (REG32(PAIR_OUT(2)) & 0x00FFFFFFu) | (~mask & 0xFFu) << 24;
}

/* Battery level from GP4[8..11] (IN_DATA45, website/docs/hardware.md): -1 on AC/external power,
 * else 0 (critical) .. 3 (full) from the 3-bit thermometer-coded voltage comparator. */
static int controls_battery(void)
{
    uint32_t in = REG32(PAIR_IN(2));
    unsigned b;
    if (in & (1u << 11))                    /* GP4[11]: 1 = AC/external power */
        return -1;
    b = (in >> 8) & 7u;                     /* GP4[8..10]: 7->3, 3->2, 1->1, 0->0 */
    return b == 7 ? 3 : b == 3 ? 2 : b == 1 ? 1 : 0;
}
