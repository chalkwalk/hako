/* SPDX-License-Identifier: MIT */
/* The WAV reader of the sample service (sdk/wav.h): what it takes from the stick's SAMPLES/,
 * converted to 48 kHz int16, and what it refuses. WAVs are built in memory. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "wav.h"

static unsigned fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: wav: " __VA_ARGS__); printf("\n"); } } while (0)

static uint8_t buf[1 << 20];
static int16_t out[1 << 18], out2[1 << 18];

static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v & 0xFFFF), put16(p + 2, v >> 16); }

/* A WAV header at buf: fmt with format, ch, rate, bits; an optional LIST chunk before data;
 * returns where the data begins. data_bytes is written as given. */
static unsigned header(unsigned format, unsigned ch, uint32_t rate, unsigned bits, int list, uint32_t data_bytes)
{
    unsigned n = 12;
    memcpy(buf, "RIFF", 4), memcpy(buf + 8, "WAVE", 4);
    memcpy(buf + n, "fmt ", 4), put32(buf + n + 4, 16);
    put16(buf + n + 8, format), put16(buf + n + 10, ch), put32(buf + n + 12, rate);
    put32(buf + n + 16, rate * ch * bits / 8), put16(buf + n + 20, ch * bits / 8), put16(buf + n + 22, bits);
    n += 24;
    if (list) {
        memcpy(buf + n, "LIST", 4), put32(buf + n + 4, 5);  /* odd: padded to 6 */
        memcpy(buf + n + 8, "INFOx", 5), buf[n + 13] = 0;
        n += 14;
    }
    memcpy(buf + n, "data", 4), put32(buf + n + 4, data_bytes);
    n += 8;
    put32(buf + 4, n - 8 + data_bytes);
    return n;
}

int main(void)
{
    struct wav_info w;
    struct wav_conv c;
    unsigned at, i, n;

    {   /* 16-bit stereo 48 kHz: as it is */
        at = header(1, 2, 48000, 16, 0, 4 * 100);
        for (i = 0; i < 200; i++)
            put16(buf + at + 2 * i, (unsigned)(int16_t)(i * 97 - 9000) & 0xFFFF);
        CHECK(wav_parse(buf, at + 400, &w) && w.ch == 2 && w.frames == 100 && w.rate == 48000 && w.bits == 16
              && w.data_at == at && w.data_bytes == 400, "16-bit stereo: not read (%u ch, %u frames)", w.ch, (unsigned)w.frames);
        CHECK(wav_frames48(&w) == 100, "16-bit stereo 48 kHz: %u frames after", (unsigned)wav_frames48(&w));
        wav_conv_init(&c, &w);
        n = wav_convert(&c, &w, buf + at, 400, out, 1000);
        CHECK(n == 100, "16-bit stereo: %u frames out", n);
        for (i = 0; i < 200 && out[i] == (int16_t)(i * 97 - 9000); i++) {}
        CHECK(i == 200, "16-bit stereo: sample %u differs", i);
    }
    {   /* 24-bit mono: the top 16 bits, rounded, kept in range */
        static const int32_t in[4] = { 0x7FFF00, -0x800000, 0x000080, 0x7FFFFF };
        at = header(1, 1, 48000, 24, 0, 12);
        for (i = 0; i < 4; i++)
            buf[at + 3 * i] = (uint8_t)in[i], buf[at + 3 * i + 1] = (uint8_t)(in[i] >> 8), buf[at + 3 * i + 2] = (uint8_t)(in[i] >> 16);
        CHECK(wav_parse(buf, at + 12, &w) && w.bits == 24 && w.frames == 4, "24-bit mono: not read");
        wav_conv_init(&c, &w);
        n = wav_convert(&c, &w, buf + at, 12, out, 100);
        CHECK(n == 4 && out[0] == 32767 && out[1] == -32768 && out[2] == 1 && out[3] == 32767,
              "24-bit: %d %d %d %d", out[0], out[1], out[2], out[3]);
    }
    {   /* A DAW's export: big chunks (bext 5000, iXML 3001, odd) before and after fmt, read as an app
         * reads it, 1 KB at a time from where the parser asks: found, data_at in the file */
        unsigned m = 12, tries = 0, k;
        uint32_t off = 0;
        int r;
        memcpy(buf, "RIFF", 4), memcpy(buf + 8, "WAVE", 4);
        memcpy(buf + m, "bext", 4), put32(buf + m + 4, 5000), memset(buf + m + 8, 'b', 5000), m += 8 + 5000;
        memcpy(buf + m, "fmt ", 4), put32(buf + m + 4, 16);
        put16(buf + m + 8, 1), put16(buf + m + 10, 2), put32(buf + m + 12, 48000);
        put32(buf + m + 16, 48000 * 4), put16(buf + m + 20, 4), put16(buf + m + 22, 16), m += 24;
        memcpy(buf + m, "iXML", 4), put32(buf + m + 4, 3001), memset(buf + m + 8, 'x', 3002), m += 8 + 3002;
        memcpy(buf + m, "data", 4), put32(buf + m + 4, 400), m += 8;
        put32(buf + 4, m - 8 + 400);
        CHECK(!wav_parse(buf, 1024, &w), "a big chunk: the first 1 KB alone taken as whole");
        r = wav_parse_at(buf, 1024, 0, &w);
        while (r < 0 && tries++ < 8) {
            off = w.next;
            k = m + 400 - off < 1024 ? m + 400 - off : 1024;
            r = wav_parse_at(buf + off, k, off, &w);
        }
        CHECK(r == 1 && w.ch == 2 && w.frames == 100 && w.data_at == m && w.data_bytes == 400,
              "a big chunk before fmt and data: not read (%d, %u ch, at %u not %u, %u reads)", r, w.ch, (unsigned)w.data_at, m, tries);
        CHECK(tries <= 4, "a big chunk: %u reads", tries);
        put16(buf + 12 + 8 + 5000 + 22, 8);  /* 8 bit, found after a seek: still refused */
        r = wav_parse_at(buf, 1024, 0, &w), tries = 0;
        while (r < 0 && tries++ < 8)
            off = w.next, r = wav_parse_at(buf + off, 1024, off, &w);
        CHECK(r == 0, "8 bit past a big chunk taken (%d)", r);
        r = wav_parse_at(buf, 1024, 0, &w);
        CHECK(r < 0 && wav_parse_at(buf + w.next, 4, w.next, &w) == 0, "a file cut inside a chunk header not refused");
    }
    {   /* 44.1 kHz: 44100 frames of 441 Hz become 48000 frames, crossings 108.84 apart */
        uint32_t nf = 44100;
        int last = -1, cross = 0, bad = 0;
        at = header(1, 1, 44100, 16, 1, 2 * nf);
        for (i = 0; i < nf; i++)
            put16(buf + at + 2 * i, (unsigned)(int16_t)lrintf(20000 * sinf(6.2831853f * 441 * i / 44100.0f + 0.3f)) & 0xFFFF);
        CHECK(wav_parse(buf, at + 2 * nf, &w) && w.rate == 44100 && w.frames == nf, "44.1 kHz with a LIST chunk: not read");
        CHECK(wav_frames48(&w) == 48000, "44.1 kHz: %u frames after, not 48000", (unsigned)wav_frames48(&w));
        wav_conv_init(&c, &w);
        n = wav_convert(&c, &w, buf + at, 2 * nf, out, 1 << 18);
        CHECK(n == 48000, "44.1 kHz: %u frames out", n);
        for (i = 1; i + 1 < n; i++)          /* rising crossings: 441 a second, 48000 / 441 = 108.84 apart */
            if (out[i - 1] < 0 && out[i] >= 0) {
                if (last >= 0 && fabsf((float)(i - (unsigned)last) - 108.84f) > 1.5f)
                    bad++;
                last = (int)i, cross++;
            }
        CHECK(cross >= 438 && cross <= 442 && !bad, "44.1 kHz: %d crossings, %d badly spaced", cross, bad);
        {   /* in pieces of 1, 7 and 4096 bytes: the same */
            static const unsigned piece[3] = { 1, 7, 4096 };
            unsigned p;
            for (p = 0; p < 3; p++) {
                unsigned got = 0, off = 0;
                wav_conv_init(&c, &w);
                while (off < 2 * nf) {
                    unsigned k = 2 * nf - off < piece[p] ? 2 * nf - off : piece[p];
                    got += wav_convert(&c, &w, buf + at + off, k, out2 + got, (1 << 18) - got);
                    off += k;
                }
                CHECK(got == n && !memcmp(out, out2, n * sizeof *out), "pieces of %u: %u frames, or different", piece[p], got);
            }
        }
    }
    {   /* refused */
        at = header(3, 1, 48000, 32, 0, 400);
        CHECK(!wav_parse(buf, at + 400, &w), "float taken");
        at = header(1, 1, 48000, 8, 0, 400);
        CHECK(!wav_parse(buf, at + 400, &w), "8 bit taken");
        at = header(1, 3, 48000, 16, 0, 600);
        CHECK(!wav_parse(buf, at + 600, &w), "3 channels taken");
        at = header(1, 1, 22050, 16, 0, 400);
        CHECK(!wav_parse(buf, at + 400, &w), "22050 Hz taken");
        header(1, 1, 48000, 16, 0, 400);
        CHECK(!wav_parse(buf, 20, &w), "cut inside fmt taken");
        at = header(1, 1, 48000, 16, 0, 400);
        memcpy(buf + at - 8, "junk", 4);
        CHECK(!wav_parse(buf, at + 400, &w), "no data chunk taken");
        memcpy(buf, "RIFX", 4);
        CHECK(!wav_parse(buf, at + 400, &w), "not RIFF taken");
    }
    {   /* WAVE_FORMAT_EXTENSIBLE with PCM: taken */
        at = header(1, 2, 48000, 16, 0, 40);
        put16(buf + 20, 0xFFFE);
        CHECK(wav_parse(buf, at + 40, &w) && w.ch == 2, "extensible PCM (with a short fmt) refused");
    }
    if (fails)
        printf("FAIL: wav: %u of %u checks\n", fails, checks);
    else
        printf("PASS: wav: 16 and 24 bit, mono and stereo, 44.1 kHz to 48 kHz in any pieces, a LIST chunk skipped, the rest refused (%u checks)\n", checks);
    return fails != 0;
}
