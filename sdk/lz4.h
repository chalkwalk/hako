/* LZ4 blocks (lz4.org's block format, no frame): how the apps and modules are kept on the unit's
 * small disk (LZ4, for a decoder this short; `hako pack` writes them).
 *
 * lz4_decode(): n bytes of block at s into d (cap bytes of room); the bytes written, or 0 if the
 * block is malformed in any way: a length or a literal run past either end, an offset before the
 * start, a block that stops in a sequence. It never writes past d + cap, whatever s holds; what
 * it wrote is only right if the caller's checksum says so. Plain C, shared with the host tests.
 * SPDX-License-Identifier: MIT */
#ifndef ELZ_LZ4_H
#define ELZ_LZ4_H

#include <stdint.h>
#include <string.h>

/* a length's extra bytes (255 means more follow); 0 if cut off or past cap */
static int lz4_len(const uint8_t **s, const uint8_t *se, uint32_t *len, uint32_t cap)
{
    unsigned b;
    do {
        if (*s >= se)
            return 0;
        b = *(*s)++;
        *len += b;
        if (*len > cap)
            return 0;
    } while (b == 255);
    return 1;
}

static uint32_t lz4_decode(const uint8_t *s, uint32_t n, uint8_t *d, uint32_t cap)
{
    const uint8_t *se = s + n;
    uint32_t o = 0;
    while (s < se) {
        unsigned t = *s++;
        uint32_t len = t >> 4, off;
        if (len == 15 && !lz4_len(&s, se, &len, cap))
            return 0;
        if (len > (uint32_t)(se - s) || len > cap - o)
            return 0;
        memcpy(d + o, s, len);
        s += len, o += len;
        if (s == se)
            return o;                       /* the last sequence: literals only */
        if (se - s < 2)
            return 0;
        off = s[0] | (uint32_t)s[1] << 8;
        s += 2;
        if (!off || off > o)
            return 0;
        len = (t & 15) + 4;
        if ((t & 15) == 15 && !lz4_len(&s, se, &len, cap))
            return 0;
        if (len > cap - o)
            return 0;
        {                                   /* byte by byte: a match may overlap what it makes */
            uint8_t *p = d + o, *q = p - off;
            uint32_t k;
            for (k = 0; k < len; k++)
                p[k] = q[k];
        }
        o += len;
    }
    return 0;                               /* empty, or stopped after a match: not a block */
}

#endif
