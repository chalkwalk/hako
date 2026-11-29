/* SPDX-License-Identifier: MIT */
/* Receiving an app over MIDI SysEx, into RAM, to run it without copying it to the disk: the
 * launcher's side of `hako run` and tools/web/sendapp.html (Web MIDI). The app is an
 * APP.BIN (`hako pack`): its 32-byte header, then the block, which goes straight to its
 * load address.
 *
 * Every message is  F0 7D 45 4C 5A <cmd> <payload> F7  (7D: the non-commercial ID; "ELZ").
 * 8-bit data is sent 7 bytes to 8: a byte of their top bits (bit i for byte i), then the 7
 * bytes' low 7 bits.
 *
 *   computer -> unit                          unit -> computer
 *   01 PING                                   41 <ASCII> who is listening ("launcher 1")
 *   02 BEGIN  enc(header, 32 bytes)           40 ACK seq(2)   (seq 0 for BEGIN and RUN)
 *   03 DATA   seq(2) enc(up to 512 bytes)     7F NAK code <ASCII reason>
 *   04 RUN    (when all is sent)
 *   05 MENU   to the launcher's menu: ACK (an app using reload.h ACKs, then restarts into it)
 *   06 FILE   enc(path[32], size, crc: 40 bytes)  a file to install instead: then DATA
 *   0A FILE_LONG  enc(size, crc, path: 8 + 1..128 bytes, no 0)  the same, for any path (launcher 8;
 *             senders use FILE when the path fits launcher 7's rule, so every launcher takes it)
 *   07 WRITE  (when all is sent): the CRC is checked, the launcher writes the file, ACK
 *   09 FREE [path]  how much room the disk has (launcher 8): 42 <KB free> <cluster bytes>, and with
 *             a path (raw ASCII, as on the disk) <bytes that file takes now>, decimal ASCII; or NAK
 *   08 OPEN   <ASCII NAME.APP>: start that app from the disk, as picked in the menu: ACK,
 *             ("(BACK)": back to the app left as it was, sdk/resume.h; the same answers)
 *             then the unit leaves USB as the app starts; or, if it can't be started, a NAK
 *             after the ACK with the launcher's reason (the computer may have no hands there)
 *
 * FILE paths: NAME.APP (into NAME/), or FOLDER[/SUB/...]/FILE.EXT in an app's folder, any depth,
 * ASX_PATH_MAX bytes at most (asx_path_ok; launcher 7 took FOLDER/SUB/ at most, in 32 bytes);
 * APP.BIN (the launcher itself) is not one. A file comes into the app area (RAM), like an app.
 *
 * seq is 14 bits, low 7 first; DATA n is bytes 512 n.. of the block, in order: the unit
 * acknowledges each one, a repeat of the last is acknowledged again (its ACK was lost), any
 * other seq is refused. RUN checks the length and CRC, acknowledges, and the app starts. The
 * sender waits for each ACK before the next message. */
#include <stdint.h>
#include <string.h>

#define ASX_CHUNK       512
#define ASX_PATH_MAX    128             /* FILE_LONG's path; FILE's field holds 32 */
#ifndef ASX_MEM
#define ASX_MEM(a)      ((uint8_t *)(uintptr_t)(a))   /* the host test maps addresses to a buffer */
#endif

enum { ASX_PING = 1, ASX_BEGIN, ASX_DATA, ASX_RUN, ASX_MENU, ASX_FILE, ASX_WRITE, ASX_OPEN, ASX_FREE_CMD, ASX_FILE_LONG };
enum { ASX_R_ACK = 0x40, ASX_R_HELLO = 0x41, ASX_R_FREE = 0x42, ASX_R_NAK = 0x7F };
enum { ASX_NONE, ASX_REPLY, ASX_START, ASX_SAVE, ASX_RUN_FILE, ASX_FREE };  /* what asx_message() wants done */

struct asx {
    uint8_t msg[8 + ASX_CHUNK * 8 / 7 + 8]; /* one message, F0 to F7 not included */
    unsigned len, in, overflow;
    uint8_t hdr[32];
    uint32_t addr, size, entry, crc;
    uint32_t next;                          /* the next DATA seq wanted */
    uint32_t got;                           /* bytes of the block received */
    unsigned file;                          /* 1: a FILE transfer (to write), 0: an app */
    char path[ASX_PATH_MAX + 1];            /* FILE: where it goes ("SYNTH/SOUNDS/PIANO.SND") */
    uint8_t reply[64];
    unsigned reply_len;
    uint32_t low, high;                     /* where an app may load */
};

static uint32_t asx_le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static uint32_t asx_crc(uint32_t crc, const uint8_t *p, uint32_t n)
{
    unsigned k;
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (k = 0; k < 8; k++)
            crc = crc & 1 ? 0xEDB88320u ^ crc >> 1 : crc >> 1;
    }
    return ~crc;
}

/* 7-bit encoded src (n bytes) to dst; the decoded length, or -1 if dst (max bytes) is short */
static int asx_decode(const uint8_t *src, unsigned n, uint8_t *dst, unsigned max)
{
    unsigned i = 0, out = 0, k;
    while (i < n) {
        unsigned top = src[i++];
        for (k = 0; k < 7 && i < n; k++, i++) {
            if (out == max)
                return -1;
            dst[out++] = src[i] | (top >> k & 1) << 7;
        }
    }
    return out;
}

static void asx_reply(struct asx *a, uint8_t cmd, const uint8_t *p, unsigned n, const char *text)
{
    static const uint8_t head[5] = { 0xF0, 0x7D, 0x45, 0x4C, 0x5A };
    unsigned len = 0;
    memcpy(a->reply, head, 5);
    len = 5;
    a->reply[len++] = cmd;
    while (n-- && len < sizeof a->reply - 1)
        a->reply[len++] = *p++ & 0x7F;
    while (text && *text && len < sizeof a->reply - 1)
        a->reply[len++] = *text++ & 0x7F;
    a->reply[len++] = 0xF7;
    a->reply_len = len;
}

static void asx_ack(struct asx *a, uint32_t seq)
{
    uint8_t s[2] = { (uint8_t)(seq & 0x7F), (uint8_t)(seq >> 7 & 0x7F) };
    asx_reply(a, ASX_R_ACK, s, 2, 0);
}

static void asx_nak(struct asx *a, uint8_t code, const char *why)
{
    asx_reply(a, ASX_R_NAK, &code, 1, why);
}

/* The answer to FREE: the free space in KB and the cluster in bytes (a page rounds each file up
 * to it), and when a path was asked about, the bytes that file takes now (taken >= 0), which
 * writing it again gives back. Decimal ASCII, a space between. */
static void asx_free(struct asx *a, uint32_t kb, uint32_t cluster, int32_t taken)
{
    char d[36];
    unsigned n = sizeof d - 1, i;
    uint32_t v[3] = { (uint32_t)taken, cluster, kb };
    d[n] = 0;
    for (i = taken < 0; i < 3; i++) {       /* from the last number back */
        do
            d[--n] = (char)('0' + v[i] % 10);
        while (v[i] /= 10);
        if (i < 2)
            d[--n] = ' ';
    }
    asx_reply(a, ASX_R_FREE, 0, 0, d + n);
}

static void asx_init(struct asx *a, uint32_t low, uint32_t high)
{
    memset(a, 0, sizeof *a);
    a->low = low;
    a->high = high;
}

/* A FILE path we may write, upper case, A-Z 0-9 _ -: NAME.APP (8.3; the launcher puts it in its
 * own folder, NAME/), or a file inside an app's folder, FOLDER/FILE.EXT or FOLDER/SUB/FILE.EXT
 * (folders 8 characters, the file's name up to 15 and its extension up to 3: an app that reads
 * its folder with FatFs has long names). Never APP.BIN, nothing loose in the root but an app:
 * the launcher lists the internal disk with fat.h, which reads only short names (launcher 7). */
static unsigned asx_word(const char **p, unsigned most)
{
    unsigned n = 0;
    while ((**p >= 'A' && **p <= 'Z') || (**p >= '0' && **p <= '9') || **p == '_' || **p == '-')
        (*p)++, n++;
    return n >= 1 && n <= most ? n : 0;
}
static int asx_path_ok(const char *p)
{
    unsigned dirs = 0;
    const char *q = p;
    if (asx_word(&q, 8) && !strcmp(q, ".APP"))
        return 1;                           /* NAME.APP */
    if (strlen(p) > ASX_PATH_MAX)           /* the only limit on depth */
        return 0;
    for (;;) {                              /* FOLDER/[SUB/...]FILE.EXT */
        q = p;
        if (!asx_word(&q, 8) || *q != '/')
            break;
        p = q + 1;
        dirs++;
    }
    if (!dirs || !asx_word(&p, 15) || *p++ != '.')
        return 0;
    return asx_word(&p, 3) && !*p;
}

/* One complete message for us (after F0 7D 45 4C 5A, before F7). */
static unsigned asx_message(struct asx *a, const uint8_t *m, unsigned n)
{
    uint8_t raw[ASX_CHUNK];
    int k;
    uint32_t seq;
    if (n < 1)
        return ASX_NONE;
    switch (m[0]) {
    case ASX_PING:
        asx_reply(a, ASX_R_HELLO, 0, 0, "launcher 8");     /* 2: OPEN; 3: OPEN (BACK); 4: a USB stick; 5: apps in folders; 6: long names; 7: any file in an app's folder; 8: FREE, and paths of any depth */
        return ASX_REPLY;
    case ASX_FREE_CMD:                      /* the launcher has the disk: it answers, asx_free() */
        if (n - 1 > ASX_PATH_MAX) {
            asx_nak(a, 9, "bad file name or size");
            return ASX_REPLY;
        }
        memcpy(a->path, m + 1, n - 1);      /* a path asked about, or none */
        a->path[n - 1] = 0;
        if (n > 1 && !asx_path_ok(a->path)) {
            a->path[0] = 0;
            asx_nak(a, 9, "bad file name or size");
            return ASX_REPLY;
        }
        return ASX_FREE;
    case ASX_MENU:                          /* here already */
        asx_ack(a, 0);
        return ASX_REPLY;
    case ASX_BEGIN:
        if (asx_decode(m + 1, n - 1, a->hdr, 32) != 32 || memcmp(a->hdr, "eapp", 4) || asx_le32(a->hdr + 4) != 1) {
            asx_nak(a, 1, "not an APP.BIN header");
            return ASX_REPLY;
        }
        a->addr = asx_le32(a->hdr + 8);
        a->size = asx_le32(a->hdr + 12);
        a->entry = asx_le32(a->hdr + 16);
        a->crc = asx_le32(a->hdr + 20);
        if (a->addr < a->low || a->size > a->high - a->addr || a->entry < a->addr || a->entry - a->addr >= a->size) {
            a->size = 0;
            asx_nak(a, 2, "bad address, size or entry");
            return ASX_REPLY;
        }
        a->next = 0;
        a->got = 0;
        a->file = 0;
        asx_ack(a, 0);
        return ASX_REPLY;
    case ASX_FILE:
    case ASX_FILE_LONG: {
        uint8_t f[8 + ASX_PATH_MAX];
        int k = asx_decode(m + 1, n - 1, f, sizeof f);
        if (m[0] == ASX_FILE ? k != 40 : k < 9 || memchr(f + 8, 0, k - 8)) {
            asx_nak(a, 1, "bad FILE message");
            return ASX_REPLY;
        }
        if (m[0] == ASX_FILE) {             /* path[32], size, crc */
            memcpy(a->path, f, 32);
            a->path[32] = 0;
            a->size = asx_le32(f + 32);
            a->crc = asx_le32(f + 36);
        } else {                            /* size, crc, path */
            a->size = asx_le32(f);
            a->crc = asx_le32(f + 4);
            memcpy(a->path, f + 8, k - 8);
            a->path[k - 8] = 0;
        }
        a->addr = a->low;
        if (!asx_path_ok(a->path) || !a->size || a->size > a->high - a->low) {
            a->size = 0;
            asx_nak(a, 9, "bad file name or size");
            return ASX_REPLY;
        }
        a->next = 0;
        a->got = 0;
        a->file = 1;
        asx_ack(a, 0);
        return ASX_REPLY;
    }
    case ASX_OPEN:                          /* the launcher ACKs, then starts it (a->path) */
        if (n - 1 > 12 || n < 2) {
            asx_nak(a, 9, "bad file name or size");
            return ASX_REPLY;
        }
        memcpy(a->path, m + 1, n - 1);
        a->path[n - 1] = 0;
        if (!strcmp(a->path, "(BACK)")) {   /* back to the app left by three clicks (sdk/resume.h) */
            asx_ack(a, 0);
            return ASX_RUN_FILE;
        }
        if (strchr(a->path, '/') || !asx_path_ok(a->path)) {   /* OPEN: an app, NAME.APP */
            asx_nak(a, 9, "bad file name or size");
            return ASX_REPLY;
        }
        asx_ack(a, 0);
        return ASX_RUN_FILE;
    case ASX_DATA:
        if (n < 3 || !a->size) {
            asx_nak(a, 3, "DATA before BEGIN");
            return ASX_REPLY;
        }
        seq = m[1] | m[2] << 7;
        if (seq + 1 == a->next) {           /* again: our ACK was lost */
            asx_ack(a, seq);
            return ASX_REPLY;
        }
        if (seq != a->next) {
            asx_nak(a, 4, "DATA out of order");
            return ASX_REPLY;
        }
        k = asx_decode(m + 3, n - 3, raw, sizeof raw);
        if (k <= 0 || (k < ASX_CHUNK && a->got + k != a->size) || a->got + k > a->size) {
            asx_nak(a, 5, "DATA of the wrong length");
            return ASX_REPLY;
        }
        memcpy(ASX_MEM(a->addr + a->got), raw, k);
        a->got += k;
        a->next++;
        asx_ack(a, seq);
        return ASX_REPLY;
    case ASX_RUN:
    case ASX_WRITE:
        if (!a->size || a->got != a->size) {
            asx_nak(a, 6, "RUN or WRITE before all the DATA");
            return ASX_REPLY;
        }
        if (a->file != (m[0] == ASX_WRITE)) {
            asx_nak(a, 10, a->file ? "a FILE is written, not run" : "an app is run, not written");
            return ASX_REPLY;
        }
        if (asx_crc(0, ASX_MEM(a->addr), a->size) != a->crc) {
            asx_nak(a, 7, "CRC mismatch");
            a->size = 0;
            return ASX_REPLY;
        }
        if (a->file)                        /* the launcher writes it, then ACKs or NAKs */
            return ASX_SAVE;
        asx_ack(a, 0);
        return ASX_START;
    }
    asx_nak(a, 8, "unknown command");
    return ASX_REPLY;
}

/* Feed MIDI bytes one at a time; returns what asx_message() wants done when a message of
 * ours ends (the reply is in a->reply), ASX_NONE otherwise. */
static unsigned asx_byte(struct asx *a, uint8_t b)
{
    static const uint8_t id[4] = { 0x7D, 0x45, 0x4C, 0x5A };
    if (b >= 0xF8)                          /* real-time bytes may come anywhere */
        return ASX_NONE;
    if (b == 0xF0) {
        a->in = 1;
        a->len = 0;
        a->overflow = 0;
        return ASX_NONE;
    }
    if (!a->in)
        return ASX_NONE;
    if (b == 0xF7) {
        a->in = 0;
        if (a->overflow || a->len < 4 || memcmp(a->msg, id, 4))
            return ASX_NONE;
        return asx_message(a, a->msg + 4, a->len - 4);
    }
    if (b & 0x80) {                         /* another status: the SysEx was cut short */
        a->in = 0;
        return ASX_NONE;
    }
    if (a->len < sizeof a->msg)
        a->msg[a->len++] = b;
    else
        a->overflow = 1;
    return ASX_NONE;
}
