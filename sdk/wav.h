/* WAV files in, for an app that plays samples:
 * PCM 16 or 24 bit, mono or stereo, 44.1 or 48 kHz, converted to 48 kHz int16 interleaved,
 * the one form an app's sample code sees. Anything else is refused, so a file the
 * user copied is either right or named as wrong, never played wrong.
 *
 * The data comes in pieces of any size (read between audio blocks), so the converter keeps its
 * place: a partial frame's bytes and the last frame, for the interpolation. 44.1 to 48 kHz is
 * linear interpolation at 147/160 of a frame a step: cheap, and the chops this serves are
 * usually pitched anyway. Plain C99, no allocation. SPDX-License-Identifier: MIT */
#ifndef ELZ_WAV_H
#define ELZ_WAV_H

#include <stdint.h>
#include <string.h>

struct wav_info {
    uint32_t rate, frames;                  /* the file's */
    unsigned ch, bits;
    uint32_t data_at, data_bytes;           /* where the samples begin in the file, and how many bytes */
    uint32_t next;                          /* wav_parse_at's -1: read again from here */
};

static uint32_t wav_le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static unsigned wav_le16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }

/* Bytes of a file from offset base (0: its start; else where an earlier call said, w->next):
 * 1 and *w if it is a WAV we read, 0 if not, -1 if the answer lies further on: read again from
 * w->next and call with that as base, *w kept between calls. Chunks before "data" (bext, iXML,
 * LIST, fact, cue...) are skipped, however big (a DAW's export can put kilobytes before data);
 * a chunk's odd length is padded, as RIFF says. A read that can't move on is a cut file: 0. */
static int wav_parse_at(const uint8_t *head, unsigned n, uint32_t base, struct wav_info *w)
{
    uint32_t at = 12;
    if (!base) {
        memset(w, 0, sizeof *w);
        if (n < 12 || memcmp(head, "RIFF", 4) || memcmp(head + 8, "WAVE", 4))
            return 0;
    } else
        at = 0;
    while (at + 8 <= n) {
        uint32_t len = wav_le32(head + at + 4);
        if (!memcmp(head + at, "fmt ", 4)) {
            unsigned tag, align;
            if (len < 16)
                return 0;
            if (at + 8 + (len >= 26 ? 26 : 16) > n)
                break;                      /* the rest of it in the next read */
            tag = wav_le16(head + at + 8);
            if (tag == 0xFFFE && len >= 26)
                tag = wav_le16(head + at + 8 + 24);  /* extensible: its sub-format's first word */
            else if (tag == 0xFFFE)
                tag = 1;                    /* (a short extensible header: taken as PCM) */
            w->ch = wav_le16(head + at + 10);
            w->rate = wav_le32(head + at + 12);
            align = wav_le16(head + at + 20);
            w->bits = wav_le16(head + at + 22);
            if (tag != 1 || (w->ch != 1 && w->ch != 2) || (w->bits != 16 && w->bits != 24)
                || (w->rate != 44100 && w->rate != 48000) || align != w->ch * w->bits / 8)
                return 0;
        } else if (!memcmp(head + at, "data", 4)) {
            if (!w->ch)                     /* (no fmt before it) */
                return 0;
            w->data_at = base + at + 8, w->data_bytes = len;
            w->frames = len / (w->ch * w->bits / 8);
            return 1;
        }
        if (len > 0x7FFFFFFFu)
            return 0;
        at += 8 + len + (len & 1);
    }
    if (base && !at)
        return 0;
    w->next = base + at;
    return -1;
}

/* The same on one buffer only (the file's first n bytes) */
static int wav_parse(const uint8_t *head, unsigned n, struct wav_info *w)
{
    return wav_parse_at(head, n, 0, w) == 1;
}

/* Frames after conversion: 48000 for a second at 44.1 kHz */
static uint32_t wav_frames48(const struct wav_info *w)
{
    return w->rate == 48000 ? w->frames : (uint32_t)(((uint64_t)w->frames * 160u + 146u) / 147u);
}

/* The converter's place between pieces */
struct wav_conv {
    uint8_t part[6];                        /* a frame's bytes not all come yet */
    unsigned npart;
    uint32_t in;                            /* input frames taken */
    uint32_t out;                           /* output frames made */
    int16_t prev[2];                        /* the last input frame (44.1 kHz) */
};
static void wav_conv_init(struct wav_conv *c, const struct wav_info *w) { (void)w; memset(c, 0, sizeof *c); }

static int16_t wav_sample(const uint8_t *p, unsigned bits)
{
    if (bits == 16)
        return (int16_t)wav_le16(p);
    {                                       /* 24 bit: rounded to 16, kept in range */
        int32_t v = (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 8;
        v = (v + 128) >> 8;
        return (int16_t)(v > 32767 ? 32767 : v);
    }
}

/* One input frame in: what output frames it completes, into out (room frames). */
static unsigned wav_frame_in(struct wav_conv *c, const struct wav_info *w, const int16_t *f, int16_t *out, unsigned room)
{
    unsigned n = 0, k;
    if (w->rate == 48000) {
        if (room) {
            for (k = 0; k < w->ch; k++)
                out[k] = f[k];
            n = 1, c->out++;
        }
        c->in++;
        return n;
    }
    /* output frame j sits at input j * 147 / 160: the ones between the last frame (in - 1) and this
     * one (in) are made now; at the file's last frame, the ones past it hold it */
    if (c->in) {
        uint32_t last = c->in - 1, total = wav_frames48(w);
        int end = c->in + 1 >= w->frames;
        while (n < room && c->out < total) {
            uint64_t p = (uint64_t)c->out * 147u;
            uint32_t i = (uint32_t)(p / 160u), fr = (uint32_t)(p % 160u);
            if (i > last && !(end && i >= c->in))
                break;
            for (k = 0; k < w->ch; k++) {
                int32_t a = i > last ? f[k] : c->prev[k], b = f[k], v;
                v = a * (int32_t)(160 - fr) + b * (int32_t)fr;
                out[n * w->ch + k] = (int16_t)(v >= 0 ? (v + 80) / 160 : -((-v + 80) / 160));
            }
            n++, c->out++;
        }
    }
    for (k = 0; k < w->ch; k++)
        c->prev[k] = f[k];
    c->in++;
    return n;
}

/* A piece of the data chunk (any length) into out, 48 kHz int16 interleaved; returns the frames
 * written. out_frames must hold in_bytes / frame_bytes * 160 / 147 + 2 frames; past the data
 * chunk's end, bytes are not read. */
static unsigned wav_convert(struct wav_conv *c, const struct wav_info *w, const uint8_t *in, unsigned in_bytes,
                            int16_t *out, unsigned out_frames)
{
    unsigned fb = w->ch * w->bits / 8, made = 0, k;
    int16_t f[2];
    while (in_bytes && c->in < w->frames) {
        unsigned take = fb - c->npart < in_bytes ? fb - c->npart : in_bytes;
        memcpy(c->part + c->npart, in, take);
        c->npart += take, in += take, in_bytes -= take;
        if (c->npart < fb)
            break;
        for (k = 0; k < w->ch; k++)
            f[k] = wav_sample(c->part + k * (w->bits / 8), w->bits);
        c->npart = 0;
        made += wav_frame_in(c, w, f, out + made * w->ch, out_frames - made);
    }
    return made;
}

#endif
