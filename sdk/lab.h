/* SPDX-License-Identifier: MIT */
/* Lab mode: the unit driven and watched from the computer over USB MIDI, for testing
 * without a hand on it, and as a remote control. `hako` is the other side. An app
 * opts in with `#define LAB` before lcd.h (which then keeps a copy of the screen in RAM,
 * 150 KB of .noinit) and uses reload.h, which passes these SysEx commands here.
 *
 * Messages are F0 7D 45 4C 5A <cmd> ... F7, as sdk/appsysex.h.
 *
 *   computer -> unit                        unit -> computer
 *   10 HELLO                                50 "lab 1 W H BUILD": BUILD the commit the app was
 *                                           built from, "-dirty" if changed, and when
 *   11 KEY type id delta+64                 40 ACK 0 0   (the event is posted, as if pressed)
 *   12 TEXT                                 52 row <chars>, one per console row (text.h)
 *   13 SHOT y(2) rows(2)                    53 y(2) enc(W pixels, RGB565 little-endian),
 *                                           a message per row, then 5F END
 *   14 CRC                                  54 crc(5 × 7 bits) of the whole screen copy
 *   15 FORWARD on                           40 ACK; then 56 type id delta+64 for each
 *                                           control event on the unit (the remote control)
 *   16 HANG 'H' 'A' 'N' 'G'                 40 ACK wd 0, wd = 1 if the watchdog runs; then
 *                                           the app stops in a loop (tests watchdog.h,
 *                                           rescue.h); 'S' 'P' 'I' 'N': a loop that still
 *                                           calls power_poll() (a livelock: the long tier)
 *   17 PEEK addr(5)                         57 addr(5) value(5): one 32-bit word read
 *                                           (registers; nothing is written)
 *
 * Event types and ids are controls.h's (EV_KEY_DOWN..., BTN_..., ENC_...); 2-byte numbers
 * are 7 bits each, low first. Replies are queued and sent a few USB packets per call of
 * lab_poll(), which reload_poll() calls, so the audio loop keeps its time. */

#ifndef APP_BUILD                           /* the Makefile's: git describe and the time */
#define APP_BUILD "?"
#endif
#ifndef LAB_PACKETS
#define LAB_PACKETS     16                  /* at most this many USB packets per lab_poll */
#endif

static struct {
    uint8_t out[16 + W * 2 * 8 / 7 + 8];    /* the message being sent */
    unsigned len, pos;
    int text_row;                           /* next console row to send, -1 none */
    int shot_y, shot_end;                   /* screenshot rows still to send */
    unsigned crc, forward, injecting, hang, peek;
    uint32_t peek_addr;
    uint8_t ev[32][3];                      /* forwarded events */
    unsigned ev_head, ev_tail;
    uint8_t pend[32];                       /* a command that came while sending: video always is */
    unsigned pend_n;
} lab = { {0}, 0, 0, -1, -1, -1 };

#ifdef LAB_VIDEO
/* The screen as a stream (`hako screen video`): the rows written since the last frame (lcd_lo, lcd_hi),
 * each from its first written column to its last. Comparing with a copy instead sent less, but
 * reading both screens 25 times a second emptied the 256 KB cache and the audio paid: 16 late
 * blocks a take, not 2. It runs on what the audio leaves, and at most `percent` of the time: a
 * frame waits for its work to fit, so a busy screen is a lower frame rate. It stops by itself
 * 5 s after the computer stops asking. */
#define LAB_VIDEO_CLOCK 372000000u
static struct {
    unsigned on, busy, y, frame, rows, scanned, percent;
    uint32_t start, work, gap, period, age, last;
} vid;
#endif

static unsigned lab_begin(uint8_t cmd)
{
    static const uint8_t head[6] = { 0xF0, 0x7D, 0x45, 0x4C, 0x5A, 0 };
    memcpy(lab.out, head, 6);
    lab.out[5] = cmd;
    lab.pos = 0;
    return 6;
}

static void lab_end(unsigned n)
{
    lab.out[n++] = 0xF7;
    lab.len = n;
}

static unsigned lab_enc(unsigned n, const uint8_t *p, unsigned len)   /* 7 bytes to 8 */
{
    unsigned i, k;
    for (i = 0; i < len; i += 7) {
        unsigned top = 0, g = len - i < 7 ? len - i : 7;
        for (k = 0; k < g; k++)
            top |= (p[i + k] >> 7) << k;
        lab.out[n++] = top;
        for (k = 0; k < g; k++)
            lab.out[n++] = p[i + k] & 0x7F;
    }
    return n;
}

static void lab_hook(uint8_t type, uint8_t id, int8_t delta)
{
    unsigned next = (lab.ev_head + 1) % 32;
    if (!lab.forward || lab.injecting || next == lab.ev_tail)
        return;
    lab.ev[lab.ev_head][0] = type;
    lab.ev[lab.ev_head][1] = id;
    lab.ev[lab.ev_head][2] = (uint8_t)(delta + 64) & 0x7F;
    lab.ev_head = next;
}

static void lab_ack(void)
{
    unsigned n = lab_begin(0x40);
    lab.out[n++] = 0;
    lab.out[n++] = 0;
    lab_end(n);
}

/* An app's own lab commands, 0x19 to 0x1F: it answers with lab_begin/lab_end (or lab_ack). */
static void (*lab_app_command)(const uint8_t *m, unsigned n);

/* A command from the computer: m[0] the command, n bytes in all. */
static void lab_command(const uint8_t *m, unsigned n)
{
    controls_hook = lab_hook;
    if (lab.len) {                          /* still sending: its turn comes in lab_next */
        /* one waits; video's own ping gives way to anything else */
        if (n <= sizeof lab.pend && (!lab.pend_n || lab.pend[0] == 0x18))
            memcpy(lab.pend, m, n), lab.pend_n = n;
        return;
    }
    switch (m[0]) {
    case 0x10: {
        static const char t[] = "lab 1 240 320 " APP_BUILD;
        unsigned k = lab_begin(0x50), i;
        for (i = 0; t[i]; i++)
            lab.out[k++] = t[i];
        lab_end(k);
        break;
    }
    case 0x11:
        if (n >= 4) {
            lab.injecting = 1;
            post(m[1], m[2], (int8_t)(m[3] - 64));
            lab.injecting = 0;
            lab_ack();
        }
        break;
    case 0x12:
#ifdef CON_ROWS
        lab.text_row = 0;
#endif
        break;
    case 0x13:
        if (n >= 5) {
            lab.shot_y = m[1] | m[2] << 7;
            lab.shot_end = lab.shot_y + (m[3] | m[4] << 7);
            if (lab.shot_end > H)
                lab.shot_end = H;
        }
        break;
#ifdef LAB_VIDEO
    case 0x18:                              /* m[1] frames a second (0 stop), m[2] %, m[3] from new */
        if (n >= 4) {
            vid.age = 0;
            if (!m[1])
                vid.on = 0;
            else {
                vid.period = LAB_VIDEO_CLOCK / m[1];
                vid.percent = m[2] < 1 ? 1 : m[2] > 50 ? 50 : m[2];
                if (m[3] || !vid.on) {      /* every row: a whole frame first */
                    unsigned y;
                    for (y = 0; y < H; y++)
                        lcd_lo[y] = 0, lcd_hi[y] = W - 1;
                    vid.on = 1, vid.busy = 0, vid.gap = 0, vid.frame = 0;
                }
            }
        }                                   /* no ACK: its pings would mix with the others' */
        break;
#endif
    case 0x14:
        lab.crc = 1;
        break;
    case 0x15:
        lab.forward = n >= 2 && m[1];
        lab_ack();
        break;
    case 0x16:
        if (n >= 5 && (!memcmp(m + 1, "HANG", 4) || !memcmp(m + 1, "SPIN", 4))) {
            lab_ack();
#ifdef WATCHDOG_H                           /* lcd.h's: there on the unit */
            lab.out[6] = wd_running();
#endif
            lab.hang = m[1] == 'S' ? 2 : 1;
        }
        break;
    case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F:
        if (lab_app_command)
            lab_app_command(m, n);
        break;
    case 0x17:
        if (n >= 6) {
            uint32_t a = 0;
            unsigned k;
            for (k = 0; k < 5; k++)
                a |= (uint32_t)(m[1 + k] & 0x7F) << (7 * k);
            lab.peek_addr = a & ~3u;
            lab.peek = 1;
        }
        break;
    }
}

static uint32_t lab_crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    unsigned k;
    while (n--) {
        c ^= *p++;
        for (k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320u ^ c >> 1 : c >> 1;
    }
    return ~c;
}

/* The next reply into lab.out, if one is due. */
#ifdef LAB_VIDEO
static void lab_video(void)
{
    unsigned n;
    if (!vid.on)
        return;
    if (!vid.busy) {
        if (TSCL - vid.start < vid.gap)
            return;
        vid.start = TSCL, vid.work = 0, vid.busy = 1, vid.y = 0, vid.rows = 0;
    }
    vid.scanned = 1;
    for (; vid.y < H; vid.y++) {
        unsigned x = lcd_lo[vid.y], count;
        if (x > lcd_hi[vid.y])
            continue;
        count = lcd_hi[vid.y] - x + 1;
        lcd_lo[vid.y] = 1, lcd_hi[vid.y] = 0;  /* first: what is drawn from now is sent next time */
        n = lab_begin(0x55);
        lab.out[n++] = vid.y & 0x7F, lab.out[n++] = vid.y >> 7;
        lab.out[n++] = x & 0x7F, lab.out[n++] = x >> 7;
        lab.out[n++] = count & 0x7F, lab.out[n++] = count >> 7;
        n = lab_enc(n, (const uint8_t *)&lcd_shadow[vid.y * W + x], count * 2);
        lab_end(n);
        vid.y++, vid.rows++;
        return;
    }
    {
        uint32_t tenths = vid.work / (LAB_VIDEO_CLOCK / 10000);    /* of a ms: the frame's work */
        n = lab_begin(0x5E);
        lab.out[n++] = vid.frame & 0x7F, lab.out[n++] = vid.frame >> 7 & 0x7F, lab.out[n++] = vid.frame >> 14 & 0x7F;
        lab.out[n++] = vid.rows & 0x7F, lab.out[n++] = vid.rows >> 7;
        lab.out[n++] = tenths & 0x7F, lab.out[n++] = tenths >> 7 & 0x7F;
        lab_end(n);
        vid.gap = vid.work / vid.percent * 100;
        if (vid.gap < vid.period)
            vid.gap = vid.period;
        vid.busy = 0, vid.frame++;
    }
}
#endif

static void lab_next(void)
{
    unsigned n, i;
    if (lab.pend_n) {
        n = lab.pend_n, lab.pend_n = 0;
        lab_command(lab.pend, n);
        if (lab.len)
            return;
    }
    if (lab.ev_tail != lab.ev_head) {
        n = lab_begin(0x56);
        for (i = 0; i < 3; i++)
            lab.out[n++] = lab.ev[lab.ev_tail][i];
        lab.ev_tail = (lab.ev_tail + 1) % 32;
        lab_end(n);
        return;
    }
#ifdef CON_ROWS
    if (lab.text_row >= 0) {
        n = lab_begin(0x52);
        lab.out[n++] = lab.text_row;
        for (i = 0; i < CON_COLS; i++) {
            char c = con_want[lab.text_row][i];
            lab.out[n++] = c >= 0x20 && c < 0x7F ? c : ' ';
        }
        lab_end(n);
        if (++lab.text_row == CON_ROWS)
            lab.text_row = -1;
        return;
    }
#endif
    if (lab.shot_y >= 0) {
        if (lab.shot_y >= lab.shot_end) {
            lab_end(lab_begin(0x5F));
            lab.shot_y = -1;
            return;
        }
        n = lab_begin(0x53);
        lab.out[n++] = lab.shot_y & 0x7F;
        lab.out[n++] = lab.shot_y >> 7 & 0x7F;
        n = lab_enc(n, (const uint8_t *)&lcd_shadow[lab.shot_y * W], W * 2);
        lab_end(n);
        lab.shot_y++;
        return;
    }
    if (lab.crc) {
        uint32_t c = lab_crc32((const uint8_t *)lcd_shadow, sizeof lcd_shadow);
        n = lab_begin(0x54);
        for (i = 0; i < 5; i++)
            lab.out[n++] = c >> (7 * i) & 0x7F;
        lab_end(n);
        lab.crc = 0;
        return;
    }
    if (lab.peek) {
        uint32_t v = *(volatile uint32_t *)(uintptr_t)lab.peek_addr;
        n = lab_begin(0x57);
        for (i = 0; i < 5; i++)
            lab.out[n++] = lab.peek_addr >> (7 * i) & 0x7F;
        for (i = 0; i < 5; i++)
            lab.out[n++] = v >> (7 * i) & 0x7F;
        lab_end(n);
        lab.peek = 0;
    }
#ifdef LAB_VIDEO
    lab_video();
#endif
}

/* Call each loop (reload_poll does): sends what is queued, a few packets at a time. */
static void lab_poll(void);

/* A screenshot in the audio's idle time too (LAB_IDLE, app.h): lab_poll alone gets one USB packet
 * away a block, 5 s a frame. This is about 0.25 s; with less idle time it only goes slower. */
static void lab_idle(void)
{
    if (lab.shot_y >= 0 || lab.pos < lab.len
#ifdef LAB_VIDEO
        || (vid.on && vid.busy)
#endif
        )
        lab_poll();
}

static void lab_poll(void)
{
    unsigned packets = 0;
#ifdef LAB_VIDEO
    uint32_t t0 = TSCL;
    if (vid.on) {
        vid.age += t0 - vid.last;
        if (vid.age > 5 * LAB_VIDEO_CLOCK)
            vid.on = 0;
    }
    vid.last = t0, vid.scanned = 0;
#endif
    while (packets < LAB_PACKETS) {
        unsigned k, left, i;
        if (lab.pos == lab.len) {
            lab.len = lab.pos = 0;
            if (lab.hang) {                 /* the ACK is out: stop here, unkicked */
                midi_flush();
                for (;;) {
#ifdef WATCHDOG_H                           /* lcd.h's: there on the unit */
                    if (lab.hang == 2)
                        power_poll();       /* kicked, but the main loop never comes round */
#endif
                }
            }
            lab_next();
            if (!lab.len)
                break;
        }
        if (midi_tx_len + 4 > sizeof midi_tx) {
            midi_flush();
            if (midi_tx_len + 4 > sizeof midi_tx)
                break;                      /* the endpoint is busy: next time */
        }
        left = lab.len - lab.pos;
        k = left < 3 ? left : 3;
        midi_tx[midi_tx_len] = left <= 3 ? 4 + k : 4;  /* CIN 4 start/continue, 5-7 end */
        for (i = 0; i < 3; i++)
            midi_tx[midi_tx_len + 1 + i] = i < k ? lab.out[lab.pos + i] : 0;
        midi_tx_len += 4;
        lab.pos += k;
        packets++;
    }
    midi_flush();
#ifdef LAB_VIDEO
    if (packets || vid.scanned)
        vid.work += TSCL - t0;
#endif
}
