/* SPDX-License-Identifier: MIT */
/* Read-only FAT12/16 on the USB disk in the SPI flash, for the standalone apps. Include after
 * spiflash.h. The disk at 0x800000 is an MBR with one FAT16 partition (on the test unit: LBA
 * 0x3F, 2 sectors per cluster; website/docs/hardware.md, "Flash and boot"). The root and one folder down
 * ("SYNTH/SYNTH.APP": an app's own folder, launch.h), 8.3 names, files read front to back. Like spiflash.h, nothing here writes. FAT32 is not handled: an
 * 8 MB disk is never formatted that way. */

#include <string.h>

#define FAT_DISK        0x800000u           /* the USB disk: sector 0 is the MBR */

struct fat_volume {
    uint32_t lba, part_sectors;             /* the first partition */
    uint8_t part_type, fat16;
    uint32_t spc, reserved, fats, root_entries, fat_size, clusters;
    uint32_t fat_start, root_start, data_start;     /* disk sectors */
};

struct fat_file {
    uint32_t size, pos;
    unsigned first, cluster;                /* the cluster pos is in */
};

static struct fat_volume fat;
static uint8_t fat_sec[512];
static uint32_t fat_next_have, fat_root_have;   /* cached sector + 1, 0 for none */

/* Forget the cached sectors (after something has written the disk: fatw.h) */
static void fat_invalidate(void)
{
    fat_next_have = fat_root_have = 0;
}

static unsigned fat_le16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t fat_le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static int fat_read_sector(uint32_t sector, uint8_t *dst)
{
    return spiflash_read(FAT_DISK + sector * 512, dst, 512);
}

/* Read the MBR and the boot sector. Returns 0 on success, else a message. */
static const char *fat_mount(void)
{
    uint32_t total;
    if (!fat_read_sector(0, fat_sec))
        return "MBR read timeout";
    if (fat_sec[510] != 0x55 || fat_sec[511] != 0xAA)
        return "no 55 AA at MBR +1FE";
    fat.part_type = fat_sec[0x1BE + 4];
    fat.lba = fat_le32(fat_sec + 0x1BE + 8);
    fat.part_sectors = fat_le32(fat_sec + 0x1BE + 12);
    if (fat.lba == 0 || fat.lba * 512 >= 0x800000)
        return "partition outside the disk";

    if (!fat_read_sector(fat.lba, fat_sec))
        return "boot sector read timeout";
    fat.spc = fat_sec[13];
    fat.reserved = fat_le16(fat_sec + 14);
    fat.fats = fat_sec[16];
    fat.root_entries = fat_le16(fat_sec + 17);
    total = fat_le16(fat_sec + 19) ? fat_le16(fat_sec + 19) : fat_le32(fat_sec + 32);
    fat.fat_size = fat_le16(fat_sec + 22);
    if (fat_le16(fat_sec + 11) != 512 || fat.spc == 0 || fat.fats == 0)
        return "not a FAT boot sector";
    if (fat.root_entries == 0 || fat.fat_size == 0)
        return "FAT32: not handled";
    fat.fat_start = fat.lba + fat.reserved;
    fat.root_start = fat.fat_start + fat.fats * fat.fat_size;
    fat.data_start = fat.root_start + (fat.root_entries * 32 + 511) / 512;
    fat.clusters = (total - (fat.data_start - fat.lba)) / fat.spc;
    fat.fat16 = fat.clusters >= 4085;
    return 0;
}

/* The FAT entry for cluster n: the next cluster, or >= 0xFF8 (FAT12) / 0xFFF8 (FAT16) at the
 * end. One FAT sector is kept, so a file's chain costs one read per 256 clusters. */
static unsigned fat_next(unsigned n)
{
    static uint8_t buf[514];                /* FAT12 entries can straddle two sectors */
    uint32_t off = fat.fat16 ? 2 * n : n + n / 2, s = fat.fat_start + off / 512;
    unsigned v;
    if (fat_next_have != s + 1) {
        if (!fat_read_sector(s, buf) || !spiflash_read(FAT_DISK + (s + 1) * 512, buf + 512, 2))
            return 0xFFFF;
        fat_next_have = s + 1;
    }
    v = fat_le16(buf + off % 512);
    if (fat.fat16)
        return v;
    v = n & 1 ? v >> 4 : v & 0xFFF;
    return v >= 0xFF8 ? 0xFFFF : v;
}

/* Root directory entry i (0-based) into dst (32 bytes). Returns 0 past the end of the
 * directory or on a read error. */
static int fat_root_entry(unsigned i, uint8_t *dst)
{
    uint32_t s = fat.root_start + i / 16;
    unsigned k;
    if (i >= fat.root_entries)
        return 0;
    if (fat_root_have != s + 1) {
        if (!fat_read_sector(s, fat_sec))
            return 0;
        fat_root_have = s + 1;
    }
    for (k = 0; k < 32; k++)
        dst[k] = fat_sec[i % 16 * 32 + k];
    return dst[0] != 0;
}

/* The 8.3 name of a directory entry as "NAME.EXT" into name[13]. */
static void fat_name(const uint8_t *e, char *name)
{
    unsigned k, j = 0;
    for (k = 0; k < 8 && e[k] != ' '; k++)
        name[j++] = e[k];
    if (e[8] != ' ') {
        name[j++] = '.';
        for (k = 8; k < 11 && e[k] != ' '; k++)
            name[j++] = e[k];
    }
    name[j] = 0;
}

/* Entry i (0-based) of a folder, given its first cluster, into dst (32 bytes); 0 past its end
 * or on a read error. Walks the chain from the start each time: folders here are small. */
static int fat_sub_entry(unsigned first, unsigned i, uint8_t *dst)
{
    static uint8_t sec[512];
    static uint32_t have;
    unsigned per = fat.spc * 16, c = first, k;
    uint32_t s;
    for (k = i / per; k && c >= 2 && c < fat.clusters + 2; k--)
        c = fat_next(c);
    if (c < 2 || c >= fat.clusters + 2)
        return 0;
    s = fat.data_start + (c - 2) * fat.spc + i % per / 16;
    if (have != s + 1) {
        if (!fat_read_sector(s, sec))
            return 0;
        have = s + 1;
    }
    for (k = 0; k < 32; k++)
        dst[k] = sec[i % 16 * 32 + k];
    return dst[0] != 0;
}

/* Entry i of the root (dir 0) or of the folder starting at cluster dir */
static int fat_entry(unsigned dir, unsigned i, uint8_t *dst)
{
    return dir ? fat_sub_entry(dir, i, dst) : fat_root_entry(i, dst);
}

/* The entry named want (n characters of it) in a folder, a file or (folder 1) a folder; 1 if found */
static int fat_find(unsigned dir, const char *want, unsigned n, int folder, uint8_t *e)
{
    char name[13];
    unsigned i;
    for (i = 0; fat_entry(dir, i, e); i++) {
        if (e[0] == 0xE5 || e[0] == '.' || (e[11] & 0x0F) == 0x0F || e[11] & 0x08
                || !(e[11] & 0x10) != !folder)  /* deleted, . and .., long-name part, label */
            continue;
        fat_name(e, name);
        if (strlen(name) == n && !memcmp(name, want, n))
            return 1;
    }
    return 0;
}

/* Open a file by its 8.3 name, upper case: in the root ("ELZ_1.BIN") or one folder down
 * ("SYNTH/SYNTH.APP"). 1 if found. */
static int fat_open(const char *want, struct fat_file *f)
{
    uint8_t e[32];
    const char *slash = strchr(want, '/');
    unsigned dir = 0;
    if (slash) {
        if (!fat_find(0, want, (unsigned)(slash - want), 1, e))
            return 0;
        dir = fat_le16(e + 26);
        want = slash + 1;
    }
    if (!dir && slash)
        return 0;
    if (!fat_find(dir, want, strlen(want), 0, e))
        return 0;
    f->size = fat_le32(e + 28);
    f->first = f->cluster = fat_le16(e + 26);
    f->pos = 0;
    return 1;
}

/* Read up to n bytes at the file position (only whole sectors: n a multiple of 512, the
 * position too, except at the end). Returns the bytes read, 0 at the end, -1 on an error. */
static int fat_read(struct fat_file *f, uint8_t *dst, unsigned n)
{
    uint32_t cluster_bytes = fat.spc * 512, left = f->size - f->pos, in, s;
    if (left == 0)
        return 0;
    in = f->pos % cluster_bytes;
    if (f->pos && in == 0) {                /* into the next cluster */
        f->cluster = fat_next(f->cluster);
        if (f->cluster < 2 || f->cluster >= fat.clusters + 2)
            return -1;
    }
    if (n > cluster_bytes - in)
        n = cluster_bytes - in;             /* clusters need not be contiguous */
    if (n > left)
        n = left;
    s = fat.data_start + (f->cluster - 2) * fat.spc + in / 512;
    if (!spiflash_read(FAT_DISK + s * 512, dst, n))
        return -1;
    f->pos += n;
    return n;
}
