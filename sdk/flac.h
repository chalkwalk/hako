/* The part of FLAC a packed sample bank uses: mono, 16-bit, fixed block size,
 * fixed and LPC subframes, Rice residuals. No CRCs: the file comes from our own disk. No heap and
 * no state between calls: one call turns a run of frames into samples.
 * SPDX-License-Identifier: MIT */
#ifndef GM_FLAC_H
#define GM_FLAC_H
#include <stdint.h>

struct flac_bits {
    const uint8_t *p, *end;
    uint64_t cache;                         /* the next bits, at the top */
    int n;                                  /* how many are valid */
};

static inline void flac_fill(struct flac_bits *b)
{
    while (b->n <= 56 && b->p < b->end) {
        b->cache |= (uint64_t)*b->p++ << (56 - b->n);
        b->n += 8;
    }
}

static inline uint32_t flac_get(struct flac_bits *b, int k)   /* k: 1 to 32 */
{
    uint32_t v;
    if (b->n < k)
        flac_fill(b);
    v = (uint32_t)(b->cache >> (64 - k));
    b->cache <<= k;
    b->n -= k;
    return v;
}

static inline int32_t flac_gets(struct flac_bits *b, int k)   /* signed, k bits */
{
    uint32_t v = flac_get(b, k), m = 1u << (k - 1);
    return (int32_t)((v ^ m) - m);
}

static inline uint32_t flac_unary(struct flac_bits *b)        /* the zeros before a 1 */
{
    uint32_t z = 0;
    for (;;) {
        uint32_t hi;
        int c;
        if (b->n < 32)
            flac_fill(b);
        hi = (uint32_t)(b->cache >> 32);
        if (hi) {
#ifdef __GNUC__
            c = __builtin_clz(hi);
#else
            for (c = 0; !(hi << c >> 31); c++)
                ;
#endif
            b->cache <<= c + 1;
            b->n -= c + 1;
            return z + c;
        }
        if (b->n <= 0)
            return z;                       /* out of data: the caller's counts end it */
        b->cache <<= 32;
        b->n -= 32;
        z += 32;
    }
}

static void flac_align(struct flac_bits *b)
{
    int k = b->n & 7;
    b->cache <<= k;
    b->n -= k;
}

static int flac_residual(struct flac_bits *b, int32_t *r, int block, int order)
{
    int method = (int)flac_get(b, 2), parts, part, i = order;
    int pbits = method ? 5 : 4, esc = method ? 31 : 15;
    if (method > 1)
        return 0;
    parts = 1 << flac_get(b, 4);
    for (part = 0; part < parts; part++) {
        int n = (block / parts) - (part ? 0 : order);
        int k = (int)flac_get(b, pbits), j;
        if (k == esc) {
            int raw = (int)flac_get(b, 5);
            for (j = 0; j < n; j++)
                r[i++] = raw ? flac_gets(b, raw) : 0;
        } else {
            for (j = 0; j < n; j++) {
                uint32_t u = flac_unary(b) << k;
                if (k)
                    u |= flac_get(b, k);
                r[i++] = (int32_t)(u >> 1) ^ -(int32_t)(u & 1);
            }
        }
    }
    return 1;
}

/* One subframe into x[block]. 1, or 0 if it isn't what packfont.py makes. */
static int flac_subframe(struct flac_bits *b, int32_t *x, int block)
{
    static const int8_t fixed[5][4] = { { 0 }, { 1 }, { 2, -1 }, { 3, -3, 1 }, { 4, -6, 4, -1 } };
    int type, wasted = 0, i, j;
    if (flac_get(b, 1))
        return 0;
    type = (int)flac_get(b, 6);
    if (flac_get(b, 1))
        wasted = (int)flac_unary(b) + 1;
    if (type == 0) {
        int32_t v = flac_gets(b, 16 - wasted);
        for (i = 0; i < block; i++)
            x[i] = v;
    } else if (type == 1) {
        for (i = 0; i < block; i++)
            x[i] = flac_gets(b, 16 - wasted);
    } else if (type >= 8 && type <= 12) {
        int order = type - 8;
        for (i = 0; i < order; i++)
            x[i] = flac_gets(b, 16 - wasted);
        if (!flac_residual(b, x, block, order))
            return 0;
        for (i = order; i < block; i++) {
            int32_t p = 0;
            for (j = 0; j < order; j++)
                p += fixed[order][j] * x[i - 1 - j];
            x[i] += p;
        }
    } else if (type >= 32) {
        int order = type - 31, prec, shift;
        int32_t c[32];
        for (i = 0; i < order; i++)
            x[i] = flac_gets(b, 16 - wasted);
        prec = (int)flac_get(b, 4) + 1;
        shift = flac_gets(b, 5);
        if (prec > 15 + 1 || shift < 0)
            return 0;
        for (i = 0; i < order; i++)
            c[i] = flac_gets(b, prec);
        if (!flac_residual(b, x, block, order))
            return 0;
        for (i = order; i < block; i++) {
            int64_t p = 0;
            for (j = 0; j < order; j++)
                p += (int64_t)c[j] * x[i - 1 - j];
            x[i] += (int32_t)(p >> shift);
        }
    } else
        return 0;
    if (wasted)
        for (i = 0; i < block; i++)
            x[i] <<= wasted;
    return 1;
}

/* Frames from s to its end into out; returns the samples made, or -1. work: 4096 + 1 words at
 * least. poll, if any, runs after each frame (the long jobs' rule, sdk/app.h). */
static int flac_decode(const uint8_t *s, unsigned len, int16_t *out, unsigned max, int32_t *work,
                       unsigned work_len, void (*poll)(void))
{
    struct flac_bits b;
    unsigned done = 0;
    b.p = s, b.end = s + len, b.cache = 0, b.n = 0;
    for (;;) {
        unsigned code, bsz, i;
        int k;
        flac_fill(&b);
        if (b.n < 32)
            return (int)done;               /* the end */
        if (flac_get(&b, 14) != 0x3FFE)
            return -1;
        flac_get(&b, 2);                    /* reserved, fixed block size */
        code = flac_get(&b, 4);
        k = (int)flac_get(&b, 4);           /* sample rate */
        flac_get(&b, 8);                    /* channels, sample size, reserved */
        {                                   /* the frame number, UTF-8 style */
            unsigned c = flac_get(&b, 8), more = 0;
            while (c & 0x80 && more < 7)
                c <<= 1, more++;
            for (more = more ? more - 1 : 0; more; more--)
                flac_get(&b, 8);
        }
        if (code == 6)
            bsz = flac_get(&b, 8) + 1;
        else if (code == 7)
            bsz = flac_get(&b, 16) + 1;
        else if (code == 1)
            bsz = 192;
        else if (code >= 2 && code <= 5)
            bsz = 576u << (code - 2);
        else if (code >= 8)
            bsz = 256u << (code - 8);
        else
            return -1;
        if (k == 12)
            flac_get(&b, 8);
        else if (k == 13 || k == 14)
            flac_get(&b, 16);
        flac_get(&b, 8);                    /* CRC-8 */
        if (bsz > work_len || done + bsz > max)
            return -1;
        if (!flac_subframe(&b, work, (int)bsz))
            return -1;
        for (i = 0; i < bsz; i++)
            out[done + i] = (int16_t)work[i];
        done += bsz;
        flac_align(&b);
        flac_get(&b, 16);                   /* CRC-16 */
        if (poll)
            poll();
    }
}
#endif
