/* SPDX-License-Identifier: MIT */
/* The launcher's install paths (sdk/appsysex.h asx_path_ok) and the computer's (tools/hako/unit.py
 * install_path) agree: the same list is run through both by run.sh. */
#include <stdio.h>
#include "appsysex.h"

static const struct { const char *p; int ok; } cases[] = {
    { "SYNTH.APP", 1 }, { "A.APP", 1 }, { "LONGNAME.APP", 1 }, { "LONGNAME9.APP", 0 },
    { "APP.BIN", 0 }, { "SYNTH.BIN", 0 }, { "synth.app", 0 }, { ".APP", 0 },
    { "SYNTH/DATA.BIN", 1 }, { "SYNTH/SOUNDS/PIANO.SND", 1 }, { "SYNTH/A/B/C.SND", 1 },
    { "SYNTH/SOUNDS/ARPEGGIATOR_23.SND", 1 }, { "SYNTH/SOUNDS/ARPEGGIATOR_2345.SND", 0 },
    { "SYNTH/NOEXT", 0 }, { "SYNTH/X.ABCD", 0 }, { "SYNTH//X.BIN", 0 }, { "/X.BIN", 0 },
    { "LONGFOLDR/X.BIN", 0 }, { "SYNTH/X.BIN/", 0 }, { "SYNTH/../X.BIN", 0 }, { "", 0 },
    /* any depth */
    { "SYNTH/DATA/PATCH/DE000001.CFG", 1 }, { "SYNTH/B/C/D/E/F/G/H/I/J/K/L/X.Y", 1 },
    { "SYNTH/AAAAAAAA/BBBBBBBB/CCCC.SND", 1 }, { "SYNTH/AAAAAAAA/BBBBBBBB/CCCCC.SND", 1 },
    /* 128 bytes at most (ASX_PATH_MAX: FILE_LONG, launcher 8; the old FILE carries 32) */
    { "SYNTH/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/X.SND", 1 },
    { "SYNTH/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/AAAAAAAA/XY.SND", 0 },
    { "SYNTH/A/../X.BIN", 0 }, { "SYNTH/A//X.BIN", 0 }, { "SYNTH/A/LONGFOLDR/X.BIN", 0 },
};

int main(void)
{
    unsigned i, bad = 0;
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++)
        if (asx_path_ok(cases[i].p) != cases[i].ok) {
            printf("FAIL %s: %d\n", cases[i].p, !cases[i].ok);
            bad++;
        }
    printf("%s paths: %u cases\n", bad ? "FAIL" : "ok", i);
    return bad != 0;
}
