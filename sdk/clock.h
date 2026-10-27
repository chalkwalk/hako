/* SPDX-License-Identifier: MIT */
/* The platform's clock: 24 ticks a quarter note (MIDI clock's PPQN) from one of three
 * sources, as events placed within each audio block.
 *
 *   CLK_INT   the tempo set with clock_set_bpm (tap tempo); runs while clk.running
 *   CLK_USB   MIDI clock from USB: give it each realtime byte (F8 tick, FA start, FB continue,
 *             FC stop) with clock_midi(); the ticks land at the next block's start
 *   CLK_SYNC  pulses on SYNC IN (slot 0 of the input; website/docs/hardware.md, "Audio"): give it each input
 *             block with clock_sync_in(); each pulse is 24/ppqn ticks, spread over the time
 *             between the last two pulses. Running while pulses come (stops after 2 s without)
 *
 * Each block: n = clock_block(ev, max) gives the block's events in order (CLK_EV_TICK,
 * START, STOP, CONTINUE, each with its frame), then clock_sync_out() writes SYNC OUT pulses
 * into the left slots.
 *
 * The transport: clk.pos is the song position, ticks from bar 1 (a tick event carries the
 * position it is at, then pos moves on). START plays from bar 1, STOP pauses (pos kept),
 * CONTINUE plays on from pos. With CLK_INT the app calls clock_play / clock_pause /
 * clock_reset, and USB MIDI's Start, Continue, Stop and Song Position (clock_midi,
 * clock_spp) do the same; with CLK_USB they come from the computer with its ticks; SYNC IN
 * plays from bar 1 when pulses begin. clk.tick_len is the tick's length in frames (the tempo). Host-tested:
 * tests/host/clock_test.c. Frames are 48 kHz; a block is BLOCK_FRAMES. */

#ifndef CLOCK_BLOCK
#define CLOCK_BLOCK     64
#endif
#define CLOCK_RATE      48000
#define CLOCK_PPQN      24
#define SYNC_PULSE      129                 /* frames, a pulse length that Sonicware's own units accept */
#define SYNC_LEVEL      ((int32_t)0xCCCCCCC0)   /* -0.4 FS: positive at the jack (measured) */
#define SYNC_THRESHOLD  0x01000000          /* -42 dBFS, measured to work with pulses from other units */

enum { CLK_INT, CLK_USB, CLK_SYNC, CLK_NSOURCES };
enum { CLK_EV_TICK = 1, CLK_EV_START, CLK_EV_STOP, CLK_EV_CONTINUE };

struct clock_ev {
    uint16_t at;                            /* frame within the block */
    uint8_t type;
    uint32_t pos;                           /* a tick's song position (ticks from bar 1) */
};

static struct {
    unsigned source, running, ppqn_in, ppqn_out;
    float tick_len;                         /* frames a tick */
    double phase;                           /* CLK_INT: frames into the current tick */
    uint32_t now;                           /* frames since start */
    uint32_t last_tick;                     /* CLK_USB / SYNC: when the last tick came */
    unsigned usb_ticks, usb_start, usb_stop, usb_cont;  /* waiting for the next block */
    uint32_t heard;                         /* CLK_USB: frame of the last tick or start (0: none yet) */
    unsigned lost;                          /* CLK_USB: the ticks stopped with no Stop: going on alone */
    uint32_t span[CLOCK_PPQN];              /* CLK_USB: the last beat's ticks, for the tempo */
    unsigned spans, span_at;
    unsigned int_event;                     /* CLK_INT: START, STOP or CONTINUE for the next block */
    uint32_t pos;                           /* the song position: ticks from bar 1 */
    uint32_t caught;                        /* CLK_INT: frames of stalls made up, all told */
    /* SYNC IN */
    unsigned level, quiet, pulses;
    uint32_t last_pulse;
    float pulse_len;                        /* frames between pulses, smoothed */
    unsigned spread_left;                   /* ticks still to place from the last pulse */
    double spread_at, spread_step;          /* when the next is due (frames, absolute) */
    uint16_t sync_at[CLOCK_BLOCK];          /* pulses found in the last input block */
    unsigned nsync;
    /* SYNC OUT */
    unsigned ticks_out, pulse_left;
} clk = { CLK_INT, 1, 2, 2, CLOCK_RATE * 60.0f / (120 * CLOCK_PPQN) };

static void clock_set_bpm(float bpm)
{
    if (bpm < 20) bpm = 20;
    if (bpm > 300) bpm = 300;
    clk.tick_len = CLOCK_RATE * 60.0f / (bpm * CLOCK_PPQN);
}

/* CLK_INT's transport. Play: from pos (bar 1 after a reset: START, else CONTINUE), the first
 * tick at once; pause: stop, pos kept; reset: stop, back to bar 1. */
static void clock_play(void)
{
    if (clk.source != CLK_INT || clk.running)
        return;
    clk.running = 1;
    clk.int_event = clk.pos ? CLK_EV_CONTINUE : CLK_EV_START;
    clk.phase = 0;
}

static void clock_pause(void)
{
    if (clk.source != CLK_INT || !clk.running)
        return;
    clk.running = 0;
    clk.int_event = CLK_EV_STOP;
}

static void clock_reset(void)
{
    if (clk.source != CLK_INT)
        return;
    clock_pause();
    clk.pos = 0;
}

/* the old start/stop: start from bar 1, or pause */
static void clock_start(int on)
{
    if (on) {
        if (clk.source == CLK_INT && clk.running)
            return;
        clk.pos = 0;
        clock_play();
    } else
        clock_pause();
}

/* Song Position Pointer from USB (sixteenths, 6 ticks each): moves pos while stopped. */
static void clock_spp(unsigned sixteenths)
{
    if (!clk.running && (clk.source == CLK_INT || clk.source == CLK_USB))
        clk.pos = 6u * sixteenths;
}

static unsigned clock_bpm10(void) { return (unsigned)(CLOCK_RATE * 600.0f / (clk.tick_len * CLOCK_PPQN) + 0.5f); }

static void clock_set_source(unsigned s)
{
    clk.source = s < CLK_NSOURCES ? s : CLK_INT;
    clk.usb_ticks = clk.usb_start = clk.usb_stop = clk.usb_cont = 0;
    clk.heard = clk.lost = clk.spans = clk.span_at = clk.last_tick = 0;
    clk.spread_left = 0, clk.pulses = 0, clk.nsync = 0;
    clk.phase = 0;
    if (clk.source != CLK_INT)
        clk.running = 0;                    /* until the source starts it */
}

/* A realtime byte from USB MIDI: the computer's clock with CLK_USB; its Start, Continue and
 * Stop drive CLK_INT's transport too. */
static void clock_midi(uint8_t b)
{
    if (clk.source == CLK_INT) {
        if (b == 0xFA)
            clk.pos = 0, clock_play();
        else if (b == 0xFB)
            clock_play();
        else if (b == 0xFC)
            clock_pause();
        return;
    }
    if (clk.source != CLK_USB)
        return;
    if (b == 0xF8)
        clk.usb_ticks++;
    else if (b == 0xFA)
        clk.usb_start = 1, clk.usb_cont = 0;
    else if (b == 0xFB)
        clk.usb_cont = 1, clk.usb_start = 0;
    else if (b == 0xFC)
        clk.usb_stop = 1;
}

/* The input block (CLOCK_BLOCK frames of left, right words): pulses on the left, AUX IN's tip,
 * where Sonicware's manual puts them (a volca's mono cable). Read naively, the codec's
 * right, the ring (it took the DMA's even word for left; audio_hw.h now swaps them). */
static void clock_sync_in(const int32_t *in)
{
    unsigned n;
    clk.nsync = 0;
    if (clk.source != CLK_SYNC)
        return;
    for (n = 0; n < CLOCK_BLOCK; n++) {
        int32_t l = in[2 * n];
        unsigned high = l > SYNC_THRESHOLD || l < -SYNC_THRESHOLD;
        if (high && !clk.level && clk.quiet >= 16)
            clk.sync_at[clk.nsync++] = n;
        clk.quiet = high ? 0 : clk.quiet + 1;
        clk.level = high;
    }
}

/* The audio stalled for this many frames and no block ran: the song goes on from where it
 * would have been. Ticks that fell in the stall come at once, at the next block's start. Only the
 * internal clock, and only while it runs: the others have their time from outside. */
static void clock_behind(unsigned frames)
{
    if (clk.source == CLK_INT && clk.running) {
        clk.phase -= frames;
        clk.caught += frames;
    }
}

static unsigned clock_add(struct clock_ev *ev, unsigned n, unsigned max, unsigned at, unsigned type)
{
    if (type == CLK_EV_START)
        clk.pos = 0;                        /* from bar 1 */
    if (n < max) {
        ev[n].at = at < CLOCK_BLOCK ? at : CLOCK_BLOCK - 1;
        ev[n].type = type;
        ev[n].pos = clk.pos;
        n++;
    }
    if (type == CLK_EV_TICK)
        clk.pos++;
    return n;
}

/* A USB tick at absolute frame t. Ticks land on block starts, so one gap is out by up to a
 * block; over a beat that is small, and a tempo change still shows within the beat. A gap
 * of many ticks is the clock stopping, not a slow tempo. */
static void clock_measure(uint32_t t)
{
    if (clk.last_tick && t - clk.last_tick > 4 * clk.tick_len + CLOCK_BLOCK)
        clk.spans = clk.span_at = 0;
    clk.last_tick = t;
    if (clk.spans) {
        unsigned n = clk.spans < CLOCK_PPQN ? clk.spans : CLOCK_PPQN;
        uint32_t oldest = clk.span[clk.spans < CLOCK_PPQN ? 0 : clk.span_at];
        float d = (float)(t - oldest) / n;
        if (d > 0)                          /* one beat in the bank, or a start of a smaller step */
            clk.tick_len += (n < CLOCK_PPQN ? 0.1f : 0.25f) * (d - clk.tick_len);
    }
    clk.span[clk.span_at] = t;
    clk.span_at = (clk.span_at + 1) % CLOCK_PPQN;
    if (clk.spans < CLOCK_PPQN)
        clk.spans++;
}

/* This block's events, in order of frame. */
static unsigned clock_block(struct clock_ev *ev, unsigned max)
{
    unsigned n = 0, i;
    uint32_t t0 = clk.now;
    switch (clk.source) {
    case CLK_INT:
        if (clk.int_event)
            n = clock_add(ev, n, max, 0, clk.int_event);
        clk.int_event = 0;
        if (!clk.running)
            break;
        while (clk.phase < CLOCK_BLOCK) {   /* a tick each tick_len frames */
            n = clock_add(ev, n, max, clk.phase > 0 ? (unsigned)clk.phase : 0, CLK_EV_TICK);
            clk.phase += clk.tick_len;
        }
        clk.phase -= CLOCK_BLOCK;
        break;
    case CLK_USB:
        if (clk.usb_stop) {
            n = clock_add(ev, n, max, 0, CLK_EV_STOP);
            clk.running = 0;
        }
        if (clk.usb_start || clk.usb_cont) {
            n = clock_add(ev, n, max, 0, clk.usb_start ? CLK_EV_START : CLK_EV_CONTINUE);
            clk.running = 1;
            clk.heard = t0 ? t0 : 1, clk.lost = 0;
        }
        if (clk.usb_stop)
            clk.lost = 0;
        for (i = 0; i < clk.usb_ticks; i++) {   /* spread across the block, in arrival order */
            unsigned at = clk.usb_ticks > 1 ? i * (CLOCK_BLOCK - 1) / (clk.usb_ticks - 1) : 0;
            clock_measure(t0 + at);
            if (clk.running)
                n = clock_add(ev, n, max, at, CLK_EV_TICK);
        }
        if (clk.usb_ticks)
            clk.heard = t0 ? t0 : 1, clk.lost = 0;
        else if (clk.running && clk.heard
                 && (float)(t0 - clk.heard) > 3 * clk.tick_len + CLOCK_BLOCK) {
            /* A cable out or a leader gone: the music goes on at its tempo, so a note ends when
             * it should, until ticks come back or a Stop. */
            if (!clk.lost)
                clk.lost = 1, clk.phase = 0;
            while (clk.phase < CLOCK_BLOCK) {
                n = clock_add(ev, n, max, clk.phase > 0 ? (unsigned)clk.phase : 0, CLK_EV_TICK);
                clk.phase += clk.tick_len;
            }
            clk.phase -= CLOCK_BLOCK;
        }
        clk.usb_ticks = clk.usb_start = clk.usb_stop = clk.usb_cont = 0;
        break;
    case CLK_SYNC: {
        unsigned per = CLOCK_PPQN / (clk.ppqn_in ? clk.ppqn_in : 1), k = 0;
        for (i = 0; i <= clk.nsync; i++) {
            /* ticks of the spread due before this pulse (or the block's end) */
            double end = i < clk.nsync ? t0 + clk.sync_at[i] : t0 + CLOCK_BLOCK;
            while (clk.spread_left && clk.spread_at < end) {
                n = clock_add(ev, n, max, (unsigned)(clk.spread_at - t0), CLK_EV_TICK);
                clk.spread_at += clk.spread_step;
                clk.spread_left--;
            }
            if (i == clk.nsync)
                break;
            {
                uint32_t t = t0 + clk.sync_at[i];
                unsigned at = clk.sync_at[i];
                while (clk.spread_left) {   /* faster than expected: the rest now */
                    n = clock_add(ev, n, max, at, CLK_EV_TICK);
                    clk.spread_left--;
                }
                if (clk.pulses && t - clk.last_pulse < 2u * CLOCK_RATE) {
                    float d = (float)(t - clk.last_pulse);
                    clk.pulse_len = clk.pulses > 1 ? clk.pulse_len + 0.5f * (d - clk.pulse_len) : d;
                    clk.tick_len = clk.pulse_len / per;
                }
                if (!clk.running) {
                    n = clock_add(ev, n, max, at, CLK_EV_START);
                    clk.running = 1;
                }
                n = clock_add(ev, n, max, at, CLK_EV_TICK);
                clk.spread_left = per - 1;
                clk.spread_step = clk.tick_len;
                clk.spread_at = t + clk.spread_step;
                clk.last_pulse = t;
                clk.pulses++;
                k++;
            }
        }
        if (clk.running && clk.pulses && (int32_t)(clk.now - clk.last_pulse) > 2 * CLOCK_RATE) {
            n = clock_add(ev, n, max, 0, CLK_EV_STOP);  /* no pulses for 2 s */
            clk.running = 0, clk.pulses = 0, clk.spread_left = 0;
        }
        (void)k;
        break;
    }
    }
    clk.now += CLOCK_BLOCK;
    return n;
}

/* SYNC OUT: a pulse on every (24 / ppqn_out)th tick, into the left words of out (CLOCK_BLOCK
 * frames of left, right); 0 elsewhere in them. The left DAC is what SYNC OUT's routing sends to
 * HPLCOM alone, the headphone jack's tip, as Sonicware's manual says. The pulses
 * reached the right DAC, so the speaker, both line outs and the headphones' ring (recorded on the
 * line outs, 2026-11-24): its even word was the right channel (audio_hw.h). */
static void clock_sync_out(const struct clock_ev *ev, unsigned n, int32_t *out)
{
    unsigned f, e = 0, per = CLOCK_PPQN / (clk.ppqn_out ? clk.ppqn_out : 1);
    for (f = 0; f < CLOCK_BLOCK; f++) {
        for (; e < n && ev[e].at <= f; e++) {
            if (ev[e].type == CLK_EV_START || ev[e].type == CLK_EV_CONTINUE)
                clk.ticks_out = ev[e].pos;  /* in step with the song position */
            if (ev[e].type == CLK_EV_TICK && clk.ticks_out++ % per == 0)
                clk.pulse_left = SYNC_PULSE;
        }
        out[2 * f] = clk.pulse_left ? (clk.pulse_left--, SYNC_LEVEL) : 0;
    }
}
