/* SPDX-License-Identifier: MIT */
/* Host test of sdk/appsysex.h: the stream `hako run --dump` writes for an APP.BIN,
 * fed through asx_byte() as the launcher does. Every message must be acknowledged with its
 * seq, the block must land at its load address, RUN must start it; then a repeated DATA, a
 * DATA out of order, a corrupted block (CRC) and an address outside the app area.
 *   asx_test APP.BIN STREAM.syx
 *   asx_test FILE STREAM.syx PATH       an install (`hako install --dump`): WRITE must ask
 *                                       for PATH to be written with FILE's bytes */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOW     0xC1800000u
#define HIGH    0xC3F00000u         /* the launcher's APP_HIGH */
static unsigned char *mem;
#define ASX_MEM(a)      (mem + ((a) - LOW))
#include "appsysex.h"

static unsigned char *slurp(const char *path, long *n)
{
    FILE *f = fopen(path, "rb");
    unsigned char *p;
    if (!f || fseek(f, 0, SEEK_END) || (*n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET))
        exit(2);
    p = malloc(*n);
    if (fread(p, 1, *n, f) != (size_t)*n)
        exit(2);
    fclose(f);
    return p;
}

static void fail(const char *why)
{
    printf("FAIL: appsysex: %s\n", why);
    exit(1);
}

/* Feed one whole message; the reply's command byte and seq. */
static unsigned feed(struct asx *a, const unsigned char *m, long n, unsigned *seq, unsigned *what)
{
    long i;
    unsigned r = ASX_NONE;
    for (i = 0; i < n; i++) {
        unsigned x = asx_byte(a, m[i]);
        if (i == 2)
            asx_byte(a, 0xF8);              /* a clock byte in the middle is ignored */
        if (x != ASX_NONE)
            r = x;
    }
    if (what)
        *what = r;
    if (r == ASX_NONE)
        return 0;
    if (seq)
        *seq = a->reply[6] | a->reply[7] << 7;
    return a->reply[5];
}

static int install_test(const unsigned char *file, long nfile, const unsigned char *s, long n, const char *path)
{
    static struct asx a;
    long start, end;
    unsigned what = ASX_NONE, cmd = 0, msgs = 0;
    static const char *const bad[] = { "APP.BIN", "ELZ_1.BIN", "X.BIN", "../X.APP", "TOOLONGNAME.APP", "synth.app",
                                       ".APP", "SYNTH/.SND", "SYNTH/A//C.SND", "SYNTH/SIXTEENCHARSNAME.SND", 0 };
    static const char *const good[] = { "SYNTH.APP", "A_1-2.APP", "SYNTH/DATA.BIN", "SYNTH/SOUNDS/PIANO.SND",
                                        "SYNTH/FIFTEENCHARSNAM.SND", "SHUTTLE/DATA/PATCH/DE000001.CFG", 0 };
    unsigned i;
    for (i = 0; bad[i]; i++)
        if (asx_path_ok(bad[i]))
            fail(bad[i]);
    for (i = 0; good[i]; i++)
        if (!asx_path_ok(good[i]))
            fail(good[i]);
    asx_init(&a, LOW, HIGH);
    for (start = 0; start < n; start = end + 1) {
        for (end = start; s[end] != 0xF7; end++)
            ;
        cmd = feed(&a, s + start, end - start + 1, 0, &what);
        msgs++;
        if (s[start + 5] != 7 && cmd != ASX_R_ACK && cmd != ASX_R_HELLO)
            fail("an install message not acknowledged");
    }
    if (what != ASX_SAVE || strcmp(a.path, path) || a.size != (unsigned long)nfile
            || memcmp(ASX_MEM(a.addr), file, nfile))
        fail("WRITE does not ask for the file to be written");
    /* RUN after a FILE is refused */
    {
        static const unsigned char run[] = { 0xF0, 0x7D, 0x45, 0x4C, 0x5A, 0x04, 0xF7 };
        if (feed(&a, run, sizeof run, 0, 0) != ASX_R_NAK || a.reply[6] != 10)
            fail("RUN of a FILE is not refused");
    }
    printf("PASS: appsysex install: %u messages, %ld bytes for %s; path rules\n", msgs, nfile, path);
    return 0;
}

/* OPEN NAME.APP: ACKed, the launcher asked to run that file; anything else refused */
static void open_test(void)
{
    static struct asx a;
    static const char *const bad[] = { "APP.BIN", "SYNTH/X.APP", "synth.app", "TOOLONGNAME.APP", "../X.APP", "", 0 };
    unsigned char m[40];
    unsigned i, what, n;
    asx_init(&a, LOW, HIGH);
    n = (unsigned)sprintf((char *)m, "\xF0\x7D\x45\x4C\x5A\x08SYNTH.APP\xF7");
    if (feed(&a, m, n, 0, &what) != ASX_R_ACK || what != ASX_RUN_FILE || strcmp(a.path, "SYNTH.APP"))
        fail("OPEN SYNTH.APP not acknowledged, or not asked to run");
    for (i = 0; bad[i]; i++) {
        n = (unsigned)sprintf((char *)m, "\xF0\x7D\x45\x4C\x5A\x08%s\xF7", bad[i]);
        if (feed(&a, m, n, 0, &what) != ASX_R_NAK || what == ASX_RUN_FILE)
            fail(bad[i][0] ? bad[i] : "OPEN with no name");
    }
}

/* launcher 8: PING says so; FREE asks the launcher (it has the disk) and asx_free() answers */
static void free_test(void)
{
    static struct asx a;
    unsigned char m[64];
    unsigned what, n;
    asx_init(&a, LOW, HIGH);
    n = (unsigned)sprintf((char *)m, "\xF0\x7D\x45\x4C\x5A\x01\xF7");
    if (feed(&a, m, n, 0, 0) != ASX_R_HELLO || memcmp(a.reply + 6, "launcher 8\xF7", 11))
        fail("PING: not launcher 8");
    n = (unsigned)sprintf((char *)m, "\xF0\x7D\x45\x4C\x5A\x09\xF7");
    feed(&a, m, n, 0, &what);
    if (what != ASX_FREE)
        fail("FREE: not asked of the launcher");
    if (a.path[0])
        fail("FREE with no path: a path kept");
    asx_free(&a, 61440, 1024, -1);
    if (a.reply[5] != ASX_R_FREE || memcmp(a.reply + 6, "61440 1024\xF7", 11) || a.reply_len != 17)
        fail("FREE: the answer is not 42 \"61440 1024\"");
    /* FREE with a path: what that file takes now as well (it is given back when written again) */
    n = (unsigned)sprintf((char *)m, "\xF0\x7D\x45\x4C\x5A\x09SYNTH/SYNTH.APP\xF7");
    feed(&a, m, n, 0, &what);
    if (what != ASX_FREE || strcmp(a.path, "SYNTH/SYNTH.APP"))
        fail("FREE with a path: not asked, or the path not kept");
    asx_free(&a, 61440, 1024, 2048);
    if (memcmp(a.reply + 6, "61440 1024 2048\xF7", 16))
        fail("FREE with a path: the answer is not \"61440 1024 2048\"");
    n = (unsigned)sprintf((char *)m, "\xF0\x7D\x45\x4C\x5A\x09../X.APP\xF7");
    if (feed(&a, m, n, 0, &what) != ASX_R_NAK || what == ASX_FREE)
        fail("FREE with a bad path: not refused");
}

int main(int argc, char **argv)
{
    static struct asx a;
    long napp, nstream, i, start, end;
    unsigned char *app, *s;
    unsigned seq, what, cmd, expect = 0, msgs = 0, started = 0;
    long data_at[4096];
    unsigned ndata = 0;
    if (argc != 3 && argc != 4)
        return 2;
    app = slurp(argv[1], &napp);
    s = slurp(argv[2], &nstream);
    mem = calloc(HIGH - LOW, 1);
    if (argc == 4)
        return install_test(app, napp, s, nstream, argv[3]);
    open_test();
    free_test();
    asx_init(&a, LOW, HIGH);

    for (start = 0; start < nstream; start = end + 1) {
        for (end = start; s[end] != 0xF7; end++)
            ;
        cmd = feed(&a, s + start, end - start + 1, &seq, &what);
        msgs++;
        switch (s[start + 5]) {
        case ASX_PING:
            if (cmd != ASX_R_HELLO)
                fail("PING");
            break;
        case ASX_BEGIN:
        case ASX_RUN:
            if (cmd != ASX_R_ACK || seq != 0)
                fail("BEGIN/RUN not acknowledged");
            if (s[start + 5] == ASX_RUN)
                started = what == ASX_START;
            break;
        case ASX_DATA:
            if (cmd != ASX_R_ACK || seq != expect++)
                fail("DATA not acknowledged in order");
            if (ndata < 4096)
                data_at[ndata++] = start;
            break;
        }
    }
    if (!started)
        fail("RUN did not start the app");
    if (a.entry != (unsigned)(app[16] | app[17] << 8 | app[18] << 16 | app[19] << 24)
            || memcmp(ASX_MEM(a.addr), app + 32, napp - 32))
        fail("the block in memory differs");

    /* again, with trouble: DATA 1 twice (a lost ACK), then DATA 3 before 2 */
    {
        long b = 0;
        for (i = 0; s[i] != 0xF7; i++)
            ;
        b = i + 1;                          /* after PING: BEGIN */
        for (i = b; s[i] != 0xF7; i++)
            ;
        feed(&a, s + b, i - b + 1, 0, 0);
        if (ndata < 4)
            fail("the test app is too small");
        for (i = 0; i < 2; i++) {
            long e;
            for (e = data_at[i]; s[e] != 0xF7; e++)
                ;
            feed(&a, s + data_at[i], e - data_at[i] + 1, 0, 0);
        }
        {
            long e;
            for (e = data_at[1]; s[e] != 0xF7; e++)
                ;
            if (feed(&a, s + data_at[1], e - data_at[1] + 1, &seq, 0) != ASX_R_ACK || seq != 1)
                fail("a repeated DATA is not acknowledged again");
            for (e = data_at[3]; s[e] != 0xF7; e++)
                ;
            if (feed(&a, s + data_at[3], e - data_at[3] + 1, 0, 0) != ASX_R_NAK || a.reply[6] != 4)
                fail("DATA out of order is not refused");
        }
    }

    /* a corrupted byte: every DATA in order, then RUN must be refused with the CRC */
    {
        unsigned char *bad = malloc(nstream);
        long e;
        memcpy(bad, s, nstream);
        bad[data_at[ndata / 2] + 20] ^= 0x01;
        for (start = 0; start < nstream; start = end + 1) {
            for (end = start; bad[end] != 0xF7; end++)
                ;
            cmd = feed(&a, bad + start, end - start + 1, 0, &what);
        }
        if (cmd != ASX_R_NAK || a.reply[6] != 7 || what == ASX_START)
            fail("a corrupted block is not refused");
        (void)e;
    }

    /* an app linked elsewhere: BEGIN refused */
    {
        unsigned char hdr[32], msg[64];
        unsigned n = 0, k;
        memcpy(hdr, app, 32);
        hdr[11] = 0xC0;                     /* load address 0xC0xxxxxx */
        memcpy(msg, "\xF0\x7D\x45\x4C\x5A\x02", 6);
        n = 6;
        for (i = 0; i < 32; i += 7) {
            unsigned top = 0;
            for (k = 0; k < 7 && i + k < 32; k++)
                top |= (hdr[i + k] >> 7) << k;
            msg[n++] = top;
            for (k = 0; k < 7 && i + k < 32; k++)
                msg[n++] = hdr[i + k] & 0x7F;
        }
        msg[n++] = 0xF7;
        if (feed(&a, msg, n, 0, 0) != ASX_R_NAK || a.reply[6] != 2)
            fail("an app outside the app area is not refused");
    }
    printf("PASS: appsysex: %u messages, %ld bytes to 0x%08x, repeat / order / CRC / range checks; OPEN from the disk\n",
           msgs, napp - 32, (unsigned)(app[8] | app[9] << 8 | app[10] << 16 | app[11] << 24));
    return 0;
}
