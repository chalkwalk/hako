/* SPDX-License-Identifier: MIT */
/* USB disk: the 8 MB USB drive (flash 0x800000; the boot menu's USB MSC shows the same) served to a
 * computer while an app runs, as USB mass storage (bulk-only transport, SCSI) on EP2 beside
 * the MIDI interface. #define USB_MSC before usbmidi.h, include this after spiflash_wr.h,
 * and call msc_poll(us) often (it works for at most about `us` microseconds, except that a
 * write which erases a flash sector stalls 50 ms; MSC_STALL() runs before that, e.g.
 * audio_silence()).
 *
 * Writes go through spiflash_wr.h, so the guard holds: nothing below 0x807000 (the MBR and
 * everything before the disk) can be written; such writes fail with "write protected".
 *
 * Sharing the disk: the computer caches the file system. While it may have the disk mounted
 * (msc.mounted: it has written, and not ejected the disk) the app must not write the disk.
 * Commands alone don't count: every computer reads the disk when it is plugged in, mounted or
 * not, and a read-write mount writes at once (the volume's dirty flag). After an eject the disk reads as "no medium" until the cable is plugged in again
 * (a bus reset) or the app calls msc_insert(). After
 * the computer has written (msc.writes changed) the app's own FAT state is stale: call
 * fat_invalidate() (fat.h) before reading files again.
 *
 * Who writes: the computer (the default, as above) or the unit. msc_take() gives the disk to
 * the app (refused while the computer may have it mounted): the computer then sees no
 * medium, even after a replug, and the app may write whenever it likes. msc_give() hands it
 * back (the flash cache flushed): the computer is told the medium changed, so it reads the
 * file system afresh. reload.h answers DISK (SysEx 08) with these; `hako disk`. */

#ifndef MSC_STALL
#define MSC_STALL()                         /* runs before a flash write that may erase */
#endif

#define MSC_DISK        0x800000u           /* flash address of LBA 0 */
#define MSC_BLOCKS      16384u              /* 8 MB of 512-byte blocks */

enum { MSC_CBW, MSC_DATA_IN, MSC_DATA_OUT, MSC_CSW };

static struct {
    unsigned state, resets;
    uint32_t tag, host_len, done, dev_len;  /* the transfer: what the host asked, sent, real */
    unsigned in;                            /* data direction to the host */
    uint8_t op, status, key, asc;           /* the command, its CSW status, sense data */
    uint32_t lba, blocks;                   /* READ/WRITE: next block, blocks left */
    uint8_t buf[512];                       /* a block, or a command's reply */
    unsigned buf_n, buf_pos;
    unsigned commands, reads, writes, errors, mounted, ejected;   /* for the app to show */
    unsigned unit;                          /* the app has the disk (msc_take): no medium */
    unsigned attention;                     /* the medium changed: say so once (msc_give) */
} msc;

static void msc_sense(uint8_t key, uint8_t asc)
{
    msc.key = key;
    msc.asc = asc;
    msc.status = key ? 1 : 0;
    if (key)
        msc.errors++;
}

/* Interface class requests: Get Max LUN (one disk) and the bulk-only reset. */
static int msc_class_request(const uint8_t *s)
{
    static const uint8_t zero[1];
    if ((s[0] & 0x1F) != 1 || s[4] != 2)
        return 0;                           /* not for interface 2 */
    if (s[0] == 0xA1 && s[1] == 0xFE) {
        ep0_send(zero, 1, s[6] | s[7] << 8);
        return 1;
    }
    if (s[0] == 0x21 && s[1] == 0xFF) {
        msc.state = MSC_CBW;
        ep0_ack();
        return 1;
    }
    return 0;
}

static void msc_be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static uint32_t msc_get32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static void msc_insert(void)
{
    msc.ejected = 0;
}

/* The disk to the app: 1, or 0 while the computer may have it mounted (eject it there). */
static int msc_take(void)
{
    if (msc.mounted && !msc.unit)
        return 0;
    msc.unit = 1;
    return 1;
}

/* The disk back to the computer, which reads it afresh. 0 if the flash could not be written. */
static int msc_give(void)
{
    int ok = flash_cache_flush();
    if (msc.unit)
        msc.unit = 0, msc.ejected = msc.mounted = 0, msc.attention = 1;
    return ok;
}

static void msc_reply(const uint8_t *p, unsigned n)
{
    memcpy(msc.buf, p, n);
    msc.buf_n = msc.dev_len = n;
}

/* A command block: set up the data stage (or none) and the status. */
static void msc_command(const uint8_t *cb)
{
    static const uint8_t inquiry[36] = {
        0x00, 0x80, 0x02, 0x02, 31, 0, 0, 0,             /* disk, removable, SPC-2 style */
        'H', 'o', 'm', 'e', 'b', 'r', 'e', 'w',
        'E', 'L', 'Z', '_', '1', ' ', 'd', 'i', 's', 'k', ' ', ' ', ' ', ' ', ' ', ' ',
        '1', '.', '0', '0',
    };
    static const uint8_t mode6[4] = { 3, 0, 0, 0 }, mode10[8] = { 0, 6, 0, 0, 0, 0, 0, 0 };
    uint8_t r[18], key = msc.key, asc = msc.asc;
    msc.op = cb[0];
    msc.buf_n = msc.buf_pos = msc.dev_len = 0;
    msc.blocks = 0;
    msc_sense(0, 0);
    msc.commands++;
    if ((msc.ejected || msc.unit) && msc.op != 0x03 && msc.op != 0x12) {
        msc_sense(2, 0x3A);                 /* medium not present */
        return;
    }
    if (msc.attention && msc.op != 0x03 && msc.op != 0x12) {
        msc.attention = 0;
        msc_sense(6, 0x28);                 /* unit attention: the medium may have changed */
        return;
    }
    switch (msc.op) {
    case 0x00:                              /* TEST UNIT READY */
    case 0x1E:                              /* PREVENT ALLOW MEDIUM REMOVAL */
    case 0x2F:                              /* VERIFY (10) */
        break;
    case 0x03:                              /* REQUEST SENSE, fixed format */
        memset(r, 0, sizeof r);
        r[0] = 0x70;
        r[2] = key;
        r[7] = 10;
        r[12] = asc;
        msc_reply(r, 18);
        break;
    case 0x12:                              /* INQUIRY */
        if (cb[1] & 1)
            msc_sense(5, 0x24);             /* vital product data: not kept */
        else
            msc_reply(inquiry, 36);
        break;
    case 0x1A:
        msc_reply(mode6, 4);                /* MODE SENSE (6): no pages, not write protected */
        break;
    case 0x5A:
        msc_reply(mode10, 8);               /* MODE SENSE (10) */
        break;
    case 0x1B:                              /* START STOP UNIT: an eject ends the mount */
        if ((cb[4] & 3) == 2) {
            msc.mounted = 0;
            msc.ejected = 1;
            if (!flash_cache_flush())
                msc_sense(3, 0x0C);
        }
        break;
    case 0x23:                              /* READ FORMAT CAPACITIES */
        memset(r, 0, 12);
        r[3] = 8;
        msc_be32(r + 4, MSC_BLOCKS);
        r[8] = 2;                           /* formatted media */
        r[10] = 512 >> 8;
        msc_reply(r, 12);
        break;
    case 0x25:                              /* READ CAPACITY (10): last block, block size */
        msc_be32(r, MSC_BLOCKS - 1);
        msc_be32(r + 4, 512);
        msc_reply(r, 8);
        break;
    case 0x28:                              /* READ (10) */
    case 0x2A:                              /* WRITE (10) */
        if (msc.op == 0x2A && !msc.ejected && !msc.unit)
            msc.mounted = 1;                /* (a read comes this way too) */
        msc.lba = msc_get32(cb + 2);
        msc.blocks = cb[7] << 8 | cb[8];
        if (msc.lba >= MSC_BLOCKS || msc.blocks > MSC_BLOCKS - msc.lba) {
            msc.blocks = 0;
            msc_sense(5, 0x21);             /* LBA out of range */
        } else
            msc.dev_len = msc.blocks * 512;
        break;
    case 0x35:                              /* SYNCHRONIZE CACHE */
        if (!flash_cache_flush())
            msc_sense(3, 0x0C);
        break;
    default:
        msc_sense(5, 0x20);                 /* invalid command operation code */
    }
}

static void msc_send_csw(void)
{
    uint8_t w[13] = { 'U', 'S', 'B', 'S' };
    uint32_t residue = msc.host_len - (msc.dev_len < msc.host_len ? msc.dev_len : msc.host_len);
    w[4] = msc.tag; w[5] = msc.tag >> 8; w[6] = msc.tag >> 16; w[7] = msc.tag >> 24;
    w[8] = residue; w[9] = residue >> 8; w[10] = residue >> 16; w[11] = residue >> 24;
    w[12] = msc.status;
    if (usb_ep_write(2, w, 13))
        msc.state = MSC_CBW;
}

/* One step; returns 0 when there was nothing it could do now. */
static int msc_step(void)
{
    uint8_t p[64];
    unsigned n, i;
    switch (msc.state) {
    case MSC_CBW:
        n = usb_ep_read(2, p);
        if (n == 0)
            return 0;
        if (n != 31 || p[0] != 'U' || p[1] != 'S' || p[2] != 'B' || p[3] != 'C')
            return 1;                       /* not a command block: dropped */
        msc.tag = p[4] | p[5] << 8 | p[6] << 16 | (uint32_t)p[7] << 24;
        msc.host_len = p[8] | p[9] << 8 | p[10] << 16 | (uint32_t)p[11] << 24;
        msc.in = p[12] >> 7;
        msc.done = 0;
        msc_command(p + 15);
        if (msc.op == 0x2A && !msc.in && msc.dev_len > msc.host_len)
            msc.blocks = msc.host_len / 512;    /* the host sends less than it asked: take that */
        msc.state = msc.host_len == 0 ? MSC_CSW : msc.in ? MSC_DATA_IN : MSC_DATA_OUT;
        return 1;
    case MSC_DATA_IN:
        if (msc.buf_pos == msc.buf_n && msc.op == 0x28 && msc.blocks) {
            if (spiflash_busy())            /* an erase in the background (flashbg.h): the computer */
                return 0;                   /* waits for it, not the loop (P5-7: ~31 late blocks) */
            if (msc.buf_n == 512)
                msc.buf_n = msc.buf_pos = 0;
            /* half a block per step (0.24 ms of SPI); its packets go before the next half */
            if (!spiflash_read(MSC_DISK + msc.lba * 512 + msc.buf_n, msc.buf + msc.buf_n, 256)) {
                msc_sense(3, 0x11);         /* unrecovered read error */
                msc.blocks = 0;
            } else if ((msc.buf_n += 256) == 512) {
                msc.lba++;
                msc.blocks--;
                msc.reads++;
            }
            return 1;
        }
        if (!usb_ep_tx_free(2))
            return 0;
        n = msc.host_len - msc.done < 64 ? msc.host_len - msc.done : 64;
        for (i = 0; i < n; i++)             /* past the real data: zeros (the CSW residue says so) */
            p[i] = msc.buf_pos < msc.buf_n ? msc.buf[msc.buf_pos++] : 0;
        usb_ep_write(2, p, n);
        msc.done += n;
        if (msc.done >= msc.host_len)
            msc.state = MSC_CSW;
        return 1;
    case MSC_DATA_OUT:
        n = usb_ep_read(2, p);
        if (n == 0)
            return 0;
        for (i = 0; i < n && msc.done < msc.host_len; i++, msc.done++)
            if (msc.op == 0x2A && msc.blocks)
                msc.buf[msc.buf_n++] = p[i];
        if (msc.buf_n == 512) {
            uint32_t a = MSC_DISK + msc.lba * 512;
            if (flash_blk_dirty && (a & ~(FLASH_SECTOR - 1)) != flash_blk_addr)
                MSC_STALL();                /* a new sector: the old one is written out */
            if (msc.status == 0 && !flash_cache_write(a, msc.buf, 512))
                msc_sense(7, 0x27);         /* write protected (below 0x807000) */
            msc.lba++;
            msc.blocks--;
            msc.buf_n = 0;
            msc.writes++;
        }
        if (msc.done >= msc.host_len) {
            if (msc.op == 0x2A) {
                MSC_STALL();
                if (!flash_cache_flush() && msc.status == 0)
                    msc_sense(3, 0x0C);     /* write error */
            }
            msc.dev_len = msc.op == 0x2A ? msc.dev_len : 0;
            msc.state = MSC_CSW;
        }
        return 1;
    case MSC_CSW:
        msc_send_csw();
        return msc.state == MSC_CBW;
    }
    return 0;
}

/* Serve the computer for about `us` microseconds at most, or until there is nothing to do. */
static void msc_poll(unsigned us)
{
    unsigned t0 = TSCL;
    if (msc.resets != usb.resets || !usb.config) {
        if (msc.resets != usb.resets)
            msc.ejected = msc.mounted = 0;  /* plugged in again */
        msc.resets = usb.resets;
        msc.state = MSC_CBW;
        if (!usb.config)
            return;
    }
    while (TSCL - t0 < us * (CYCLES_PER_MS / 1000) && msc_step())
        ;
}
