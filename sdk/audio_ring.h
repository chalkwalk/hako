/* The output ring's "ran dry" test (audio_hw.h, three blocks), plain C for the host test.
 * start: when the block playing began; last_due: when the last block filled began, or begins;
 * block: a block's cycles. Both times come from BCNT, to about a word (~3,900 cycles). Playing the
 * last block filled, start is about last_due; the ring run dry, the DMA replays an old block from
 * about last_due + block on. So the line is half way between: on it (the old ">= last_due + block")
 * about half of the real ones read as a full ring and went uncounted (review, 2026-11-22). Returns
 * the blocks late (0: not dry). SPDX-License-Identifier: MIT */
#ifndef AUDIO_RING_H
#define AUDIO_RING_H

#include <stdint.h>

static unsigned audio_ring_late(uint32_t start, uint32_t last_due, uint32_t block)
{
    int32_t d = (int32_t)(start - last_due) - (int32_t)(block / 2);
    return d < 0 ? 0 : 1 + (unsigned)d / block;
}

/* When the block filled next begins to play: the block playing (p) began at start, the last filled
 * is last; the ring holds (last - p) blocks queued past the one playing. */
static uint32_t audio_ring_due(uint32_t start, unsigned p, unsigned last, unsigned n, uint32_t block)
{
    return start + (1 + (last + n - p) % n) * block;
}

/* A block filled late (now past due): counted, unless it is the first after a stall
 * (audio_silence, audio_drain, the first block). That one is the block after the one playing,
 * which may begin a word after the stall ends, so a pass of normal length was counted late by
 * where the stall happened to end (undo_load, 2026-11-23); what it replays is the stall's own
 * silence, part of the gap meant. (Filling the block after it instead, a block away, clicked
 * AUX IN through every 0.13 s on the unit, 2026-11-24: the restart is left as it was.) */
static int audio_ring_counts(int after_stall, uint32_t now, uint32_t due)
{
    return !after_stall && (int32_t)(now - due) > 0;
}

#endif
