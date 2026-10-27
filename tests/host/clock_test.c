/* SPDX-License-Identifier: MIT */
/* Host test of sdk/clock.h: the internal clock's ticks, SYNC IN pulses (2 PPQN) spread into
 * 24 PPQN with the tempo found from them, MIDI clock from USB with start and stop, and
 * SYNC OUT pulses. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: clock: " __VA_ARGS__); puts(""); exit(1); } } while (0)
#include "clock.h"

static struct clock_ev ev[64];

static unsigned count(unsigned blocks, unsigned type, uint32_t *first_at)
{
    unsigned b, i, n, c = 0;
    for (b = 0; b < blocks; b++) {
        n = clock_block(ev, 64);
        for (i = 0; i < n; i++)
            if (ev[i].type == type) {
                if (!c && first_at)
                    *first_at = b * CLOCK_BLOCK + ev[i].at;
                c++;
            }
    }
    return c;
}

int main(void)
{
    static int32_t in[2 * CLOCK_BLOCK], out[2 * CLOCK_BLOCK];
    unsigned b, i, n, ticks, pulses;
    uint32_t at = 0;

    /* internal, 120 BPM: 48 ticks a second, every 1000 frames */
    clock_set_bpm(120);
    ticks = count(750, CLK_EV_TICK, &at);   /* 750 blocks = 1 s */
    CHECK(ticks == 48 && at == 0, "internal: %u ticks in 1 s, first at %u", ticks, at);
    CHECK(clock_bpm10() == 1200, "bpm %u", clock_bpm10());
    clk.running = 0;
    CHECK(count(100, CLK_EV_TICK, 0) == 0, "stopped but ticking");
    clk.running = 1;

    /* SYNC IN: 2 PPQN at 100 BPM = a pulse each 14400 frames, 3 ms long, at +0.5 FS */
    clock_set_source(CLK_SYNC);
    clk.ppqn_in = 2;
    ticks = 0, pulses = 0;
    {
        unsigned starts = 0;
        uint32_t t = 0, next = 5000;
        for (b = 0; b < 750 * 4; b++) {     /* 4 s */
            for (i = 0; i < CLOCK_BLOCK; i++, t++) {
                int on = t >= next && t < next + 144;
                if (t == next + 144)
                    next += 14400, pulses++;
                /* the pulses on the left (AUX IN's tip); loud audio on the right (the ring), bursts
                 * with gaps, which must not count */
                in[2 * i] = on ? 0x40000000 : 0x10000;  /* a little noise below the threshold */
                in[2 * i + 1] = (t / 3000) % 2 ? ((t / 50) % 2 ? 0x30000000 : -0x30000000) : 0;
            }
            clock_sync_in(in);
            n = clock_block(ev, 64);
            for (i = 0; i < n; i++)
                ticks += ev[i].type == CLK_EV_TICK, starts += ev[i].type == CLK_EV_START;
        }
        CHECK(starts == 1, "sync: %u starts", starts);
        /* pulses 1..N each give 12 ticks; the last one's are still being spread */
        CHECK(ticks >= 12 * (pulses - 1) && ticks <= 12 * pulses + 1, "sync: %u ticks for %u pulses", ticks, pulses);
        CHECK(clock_bpm10() >= 995 && clock_bpm10() <= 1005, "sync: %u BPM x10 (want 1000)", clock_bpm10());
        /* silence: stops after 2 s */
        memset(in, 0, sizeof in);
        for (b = 0, i = 0; b < 750 * 3; b++) {
            clock_sync_in(in);
            n = clock_block(ev, 64);
            for (; n; n--)
                i += ev[n - 1].type == CLK_EV_STOP;
        }
        CHECK(i == 1 && !clk.running, "sync: no stop after silence (%u)", i);
    }

    /* USB: start, 24 ticks a beat at 90 BPM (a tick each 1333 frames), then stop */
    clock_set_source(CLK_USB);
    clock_midi(0xFA);
    {
        unsigned starts = 0, stops = 0;
        double next = 100;
        ticks = 0;
        for (b = 0; b < 750 * 2; b++) {
            while (next < (b + 1) * CLOCK_BLOCK) {
                clock_midi(0xF8);
                next += 48000.0 * 60 / (90 * 24);
            }
            n = clock_block(ev, 64);
            for (i = 0; i < n; i++)
                ticks += ev[i].type == CLK_EV_TICK, starts += ev[i].type == CLK_EV_START;
        }
        CHECK(starts == 1 && ticks == 72, "usb: %u starts, %u ticks in 2 s (want 72)", starts, ticks);
        CHECK(clock_bpm10() >= 880 && clock_bpm10() <= 920, "usb: %u BPM x10 (want 900)", clock_bpm10());
        clock_midi(0xFC);
        n = clock_block(ev, 64);
        for (i = 0; i < n; i++)
            stops += ev[i].type == CLK_EV_STOP;
        clock_midi(0xF8);
        n = clock_block(ev, 64);
        CHECK(stops == 1 && n == 0, "usb: stop, then ticks still passed (%u)", n);
    }

    /* SYNC OUT: 2 PPQN from the internal clock at 120 BPM: a pulse each 12 ticks = 12000 frames */
    clock_set_source(CLK_INT);
    clk.running = 1, clk.ppqn_out = 2;
    clock_set_bpm(120);
    {
        unsigned rises = 0, high = 0, prev = 0, even_kept = 1;
        for (b = 0; b < 750; b++) {
            n = clock_block(ev, 64);
            for (i = 0; i < CLOCK_BLOCK; i++)
                out[2 * i + 1] = 12345;     /* the music's channel: left as it is */
            clock_sync_out(ev, n, out);
            for (i = 0; i < CLOCK_BLOCK; i++) {
                unsigned on = out[2 * i] != 0;   /* the left: the headphones' tip */
                even_kept &= out[2 * i + 1] == 12345;
                rises += on && !prev;
                high += on;
                prev = on;
            }
        }
        CHECK(rises == 4 && high == 4 * SYNC_PULSE, "sync out: %u pulses, %u frames high in 1 s", rises, high);
        CHECK(even_kept, "sync out: the right (the music) was written");
    }
    {                                       /* the transport: play, pause, play on, reset, positions */
        unsigned i, n, last = 0, cont = 0, starts = 0, b;
        clock_set_source(CLK_INT);
        clock_set_bpm(120);
        clock_reset();
        clock_block(ev, 64);
        CHECK(clk.pos == 0 && !clk.running, "reset: pos %u", clk.pos);
        clock_play();
        for (b = 0; b < 375 * 2; b++) {     /* 1 s: 48 ticks, positions 0..47 */
            n = clock_block(ev, 64);
            for (i = 0; i < n; i++) {
                starts += ev[i].type == CLK_EV_START;
                if (ev[i].type == CLK_EV_TICK)
                    CHECK(ev[i].pos == last++, "tick at %u, want %u", ev[i].pos, last - 1);
            }
        }
        CHECK(starts == 1 && last >= 47 && last <= 49, "play: %u starts, %u ticks", starts, last);
        clock_pause();
        n = clock_block(ev, 64);
        CHECK(n == 1 && ev[0].type == CLK_EV_STOP && !clk.running, "pause");
        CHECK(count(375, CLK_EV_TICK, 0) == 0 && clk.pos == last, "paused: ticks, or pos %u moved from %u", clk.pos, last);
        clock_play();                       /* on from where it was */
        n = clock_block(ev, 64);
        for (i = 0; i < n; i++) {
            cont += ev[i].type == CLK_EV_CONTINUE;
            CHECK(ev[i].type != CLK_EV_START, "play after pause: START");
            if (ev[i].type == CLK_EV_TICK)
                CHECK(ev[i].pos == last++, "on: tick at %u, want %u", ev[i].pos, last - 1);
        }
        CHECK(cont == 1, "play after pause: no CONTINUE");
        clock_reset();
        clock_block(ev, 64);
        CHECK(clk.pos == 0 && !clk.running, "reset while playing: pos %u", clk.pos);
        clock_spp(16);                      /* Song Position: bar 2 (16 sixteenths) */
        CHECK(clk.pos == 96, "SPP 16: pos %u", clk.pos);
        clock_midi(0xFB);                   /* USB Continue drives the internal clock too */
        n = clock_block(ev, 64);
        CHECK(n >= 2 && ev[0].type == CLK_EV_CONTINUE && ev[1].type == CLK_EV_TICK && ev[1].pos == 96, "USB Continue at 96");
        clock_midi(0xFC);
        clock_block(ev, 64);
        CHECK(!clk.running, "USB Stop");
        clock_midi(0xFA);
        n = clock_block(ev, 64);
        CHECK(n >= 2 && ev[0].type == CLK_EV_START && ev[1].pos == 0, "USB Start: from bar 1");
        clock_set_source(CLK_USB);          /* the computer's clock: Continue goes on */
        clk.pos = 240;
        clock_midi(0xFB), clock_midi(0xF8);
        n = clock_block(ev, 64);
        CHECK(n == 2 && ev[0].type == CLK_EV_CONTINUE && ev[1].type == CLK_EV_TICK && ev[1].pos == 240, "USB clock: Continue");
        clock_set_source(CLK_INT);
    }
    /* USB: the leader's ticks stop with no Stop (a cable out): it goes on at the tempo and
     * says so; ticks back end that; a Stop ends it; never from a clock that never ran */
    {
        unsigned b, i, n, ticks = 0;
        float frames = 0;
        clock_set_source(CLK_USB);
        for (b = 0; b < 200; b++)           /* never started: nothing, however long */
            CHECK(!clock_block(ev, 64) && !clk.lost, "usb: ticks from no clock");
        clock_midi(0xFA);
        for (b = 0; b < 1500; b++) {        /* 120 BPM: a tick each 1000 frames */
            frames += CLOCK_BLOCK;
            if (frames >= 1000)
                frames -= 1000, clock_midi(0xF8);
            clock_block(ev, 64);
        }
        CHECK(clock_bpm10() >= 1195 && clock_bpm10() <= 1205, "usb: %u BPM x10 (want 1200), from block-sized gaps", clock_bpm10());
        for (b = 0; b < 1500 && !clk.lost; b++)
            clock_block(ev, 64);
        CHECK(clk.lost && b * CLOCK_BLOCK < 4 * 1000 + 2 * CLOCK_BLOCK + 1000, "usb: clock lost after %u frames", b * CLOCK_BLOCK);
        for (b = 0, ticks = 0; b < 1500; b++)   /* 96000 frames: 96 ticks, in time */
            for (n = clock_block(ev, 64), i = 0; i < n; i++)
                ticks += ev[i].type == CLK_EV_TICK;
        CHECK(ticks >= 95 && ticks <= 97, "usb: alone, %u ticks (want 96)", ticks);
        clock_midi(0xF8);
        n = clock_block(ev, 64);
        CHECK(!clk.lost && n == 1, "usb: a tick back: lost %u, %u events", clk.lost, n);
        CHECK(clock_bpm10() >= 1195 && clock_bpm10() <= 1205, "usb: the gap moved the tempo: %u", clock_bpm10());
        for (b = 0; b < 300; b++)
            clock_block(ev, 64);
        CHECK(clk.lost, "usb: lost again");
        clock_midi(0xFC);
        n = clock_block(ev, 64);
        CHECK(!clk.lost && !clk.running && n == 1 && ev[0].type == CLK_EV_STOP, "usb: Stop ends it");
        for (b = 0; b < 300; b++)
            CHECK(!clock_block(ev, 64), "usb: ticks after a Stop");
        clock_set_source(CLK_INT);
        clk.tick_len = CLOCK_RATE * 60.0f / (120 * CLOCK_PPQN), clk.running = 1;
    }
    puts("PASS: clock: internal ticks, SYNC IN 2 PPQN -> 24 at 100 BPM, USB clock start/ticks/stop, SYNC OUT pulses, "
         "transport (play, pause, play on, reset, Song Position, MIDI Start/Continue/Stop)");
    /* a stall: ticks owed come at once at the next block, then the grid is where it would have
     * been; a stopped clock or an outside one takes no catching up */
    {
        uint32_t ref[2], pos[2];
        unsigned k;
        for (k = 0; k < 2; k++) {
            memset(&clk.pos, 0, sizeof clk.pos);
            clk.source = CLK_INT, clk.running = 1, clk.int_event = 0, clk.phase = 0, clk.caught = 0;
            clock_set_bpm(120);
            count(10, CLK_EV_TICK, NULL);
            if (k) {                        /* 2500 frames lost, and 2500 frames fewer run */
                clock_behind(CLOCK_BLOCK * 39 + 4);
                n = clock_block(ev, 64);
                CHECK(n >= 3, "%u ticks after the stall, wanted the 3 owed", n);
                CHECK(ev[0].at == 0 && ev[1].at == 0 && ev[2].at == 0, "owed ticks at %u %u %u", ev[0].at, ev[1].at, ev[2].at);
                count(60, CLK_EV_TICK, &at);
            } else {
                count(39, CLK_EV_TICK, NULL);
                count(61, CLK_EV_TICK, &at);
            }
            ref[k] = at, pos[k] = clk.pos;
        }
        CHECK(pos[0] == pos[1], "position %u after a stall, %u without", pos[1], pos[0]);
        CHECK(clk.caught == CLOCK_BLOCK * 39 + 4, "caught %u", clk.caught);
        (void)ref;
        clk.running = 0, clk.caught = 0, clock_behind(1000);
        CHECK(!clk.caught, "a stopped clock caught up");
        clk.running = 1, clk.source = CLK_USB, clock_behind(1000);
        CHECK(!clk.caught, "the USB clock caught up");
        clk.source = CLK_INT, clk.phase = 0;
    }
    return 0;
}
