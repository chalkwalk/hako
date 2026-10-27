/* SPDX-License-Identifier: MIT */
/* The audio ring's "ran dry" test (sdk/audio_ring.h): with three blocks, start is when the block
 * playing began and last_due when the last block filled began (or begins); both read from BCNT to
 * about a word, so the dry case sits a few thousand cycles either side of last_due + BLOCK. The
 * review of 2026-11-22: ">= last_due + BLOCK" missed about half of the real ones. */
#include <stdio.h>
#include <stdint.h>
#include "audio_ring.h"

static unsigned fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
    const uint32_t B = 2000000, w = 3875;   /* about a block and a word at 372 MHz */
    uint32_t due = 0xFFFFFFFFu - 3 * B;     /* (near the wrap) */
    CHECK(audio_ring_late(due, due, B) == 0, "playing the last block filled is not late");
    CHECK(audio_ring_late(due - B, due, B) == 0 && audio_ring_late(due - B + w, due, B) == 0, "a block still queued is not late");
    CHECK(audio_ring_late(due + w, due, B) == 0, "the last block a word late in the reading is not late");
    CHECK(audio_ring_late(due + B - w, due, B) == 1, "dry, read a word early: one late block");
    CHECK(audio_ring_late(due + B + w, due, B) == 1, "dry, read a word late: one late block");
    CHECK(audio_ring_late(due + 2 * B - w, due, B) == 2 && audio_ring_late(due + 3 * B + w, due, B) == 3,
          "dry for longer: a late block each");
    CHECK(audio_ring_late(due + B / 2 - 1, due, B) == 0 && audio_ring_late(due + B / 2 + 1, due, B) == 1, "the line half way");
    {                                       /* after a stall (audio_silence, a load): the first block
                                             * filled may be due a word after the stall ends; filled
                                             * past that, it isn't counted (it replays the stall's own
                                             * silence). Any later one is (undo_load, 2026-11-23) */
        uint32_t due2 = 0xFFFFFFFFu - B / 3;
        CHECK(!audio_ring_counts(1, due2 + B / 2, due2), "the first fill after a stall, past due, counted late");
        CHECK(audio_ring_counts(0, due2 + 1, due2) && !audio_ring_counts(0, due2 - 1, due2), "a fill past due not counted late");
        CHECK(audio_ring_due(due2, 1, 2, 3, B) == due2 + 2 * B, "the due time of a block with one queued");
    }
    printf(fails ? "audio_ring: %u of %u checks FAILED\n" : "audio_ring: ALL PASS (%u checks)\n", fails ? fails : checks, checks);
    return fails != 0;
}
