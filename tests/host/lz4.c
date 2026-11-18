/* SPDX-License-Identifier: MIT */
/* sdk/lz4.h unpacks what tools/hako/lz4.py packs: lz4 IN.lz4 OUT.raw SIZE (formats.py runs it). */
#include <stdio.h>
#include <stdlib.h>
#include "lz4.h"

int main(int argc, char **argv)
{
    static uint8_t in[1 << 22], out[1 << 22];
    FILE *f;
    size_t n;
    uint32_t got, want;
    if (argc != 4)
        return 2;
    f = fopen(argv[1], "rb");
    n = fread(in, 1, sizeof in, f);
    fclose(f);
    want = (uint32_t)atol(argv[3]);
    got = lz4_decode(in, (uint32_t)n, out, sizeof out);
    f = fopen(argv[2], "wb");
    fwrite(out, 1, got, f);
    fclose(f);
    return got != want;
}
