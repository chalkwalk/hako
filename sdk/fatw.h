/* SPDX-License-Identifier: MIT */
/* Writing files to the root of the USB disk's FAT16 volume. Include after fat.h and
 * spiflash_wr.h (whose guard keeps every write inside the disk). 8.3 names, upper case.
 *
 *   fatw_begin()                    once after fat_mount: loads the FAT into RAM
 *   fatw_create("LOG.TXT", &w)      replaces a file of that name, or makes a new one
 *   fatw_write(&w, data, n)         appends, allocating clusters as it goes
 *   fatw_close(&w)                  writes the data, both FAT copies and the entry
 *
 * Until fatw_close the disk is unchanged apart from the data clusters, which are free
 * ones, so an interrupted write loses only that file. A file being replaced keeps its
 * clusters until the close, which frees them, so it survives an interruption. One file at a
 * time. FAT16 only, up to 32 FAT sectors (the unit has 0x20). */

#define FATW_MAX_FAT    (32 * 512)

static uint8_t fatw_table[FATW_MAX_FAT];
static unsigned fatw_hint;                  /* where the free-cluster search starts */

struct fatw_file {
    unsigned slot;                          /* root entry index */
    unsigned first, last;                   /* clusters; 0 while empty */
    unsigned old_first;                     /* the replaced file's chain, freed at the close */
    uint32_t size;
    uint8_t name[11];                       /* as in the directory entry */
    int error;
};

static int fatw_fail(struct fatw_file *w)
{
    w->error = 1;
    return 0;
}

static unsigned fatw_get(unsigned n) { return fatw_table[2 * n] | fatw_table[2 * n + 1] << 8; }
static void fatw_set(unsigned n, unsigned v) { fatw_table[2 * n] = v; fatw_table[2 * n + 1] = v >> 8; }

static const char *fatw_begin(void)
{
    unsigned i;
    if (!fat.fat16)
        return "writing needs FAT16";
    if (fat.fat_size * 512 > FATW_MAX_FAT)
        return "FAT too large to write";
    for (i = 0; i < fat.fat_size; i++)
        if (!fat_read_sector(fat.fat_start + i, fatw_table + 512 * i))
            return "FAT read timeout";
    fatw_hint = 2;
    return 0;
}

/* "NAME.EXT" to the 11-byte padded form; 0 if it is not a plain 8.3 name */
static int fatw_83(const char *s, uint8_t *e)
{
    unsigned i = 0, k;
    for (k = 0; k < 11; k++)
        e[k] = ' ';
    for (k = 0; s[i] && s[i] != '.'; i++, k++) {
        if (k >= 8)
            return 0;
        e[k] = s[i];
    }
    if (s[i] == '.') {
        for (i++, k = 8; s[i]; i++, k++) {
            if (k >= 11)
                return 0;
            e[k] = s[i];
        }
    }
    return e[0] != ' ';
}

static int fatw_create(const char *name, struct fatw_file *w)
{
    uint8_t e[32];
    unsigned i, k, free_slot = ~0u;
    w->first = w->last = w->old_first = 0;
    w->size = 0;
    w->error = !fatw_83(name, w->name);
    if (w->error)
        return 0;
    for (i = 0; i < fat.root_entries; i++) {
        int end;
        e[0] = 1;                           /* stays 1 if the read fails */
        end = !fat_root_entry(i, e);
        if (end && e[0] != 0)
            return fatw_fail(w);         /* a read error, not the end */
        if (end || e[0] == 0xE5) {
            if (free_slot == ~0u)
                free_slot = i;
            if (end)
                break;
            continue;
        }
        if (e[11] & 0x18)
            continue;
        for (k = 0; k < 11 && e[k] == w->name[k]; k++)
            ;
        if (k == 11) {                      /* replace: its chain is freed at the close */
            w->old_first = fat_le16(e + 26);
            w->slot = i;
            return 1;
        }
    }
    if (free_slot == ~0u)
        return fatw_fail(w);             /* the root is full */
    w->slot = free_slot;
    return 1;
}

static unsigned fatw_alloc(void)
{
    unsigned n, c;
    for (n = 0; n < fat.clusters; n++) {
        c = 2 + (fatw_hint - 2 + n) % fat.clusters;
        if (fatw_get(c) == 0) {
            fatw_set(c, 0xFFFF);
            fatw_hint = c + 1;
            return c;
        }
    }
    return 0;
}

static int fatw_write(struct fatw_file *w, const uint8_t *p, unsigned n)
{
    uint32_t cluster_bytes = fat.spc * 512;
    while (n && !w->error) {
        uint32_t in = w->size % cluster_bytes, k = cluster_bytes - in < n ? cluster_bytes - in : n;
        if (in == 0) {
            unsigned c = fatw_alloc();
            if (!c)
                return fatw_fail(w);     /* the disk is full */
            if (w->last)
                fatw_set(w->last, c);
            else
                w->first = c;
            w->last = c;
        }
        if (!flash_cache_write(FAT_DISK + (fat.data_start + (w->last - 2) * fat.spc) * 512 + in, p, k))
            return fatw_fail(w);
        w->size += k;
        p += k;
        n -= k;
    }
    return !w->error;
}

static int fatw_close(struct fatw_file *w)
{
    uint8_t *e;
    unsigned i, k;
    if (w->error || !flash_cache_flush())
        return 0;
    {                                       /* free the replaced file's chain */
        unsigned c = w->old_first, n = 0;
        while (c >= 2 && c < fat.clusters + 2 && n++ < fat.clusters) {
            unsigned next = fatw_get(c);
            fatw_set(c, 0);
            c = next;
        }
    }
    for (k = 0; k < fat.fats; k++)          /* every FAT copy */
        if (!flash_cache_write(FAT_DISK + (fat.fat_start + k * fat.fat_size) * 512, fatw_table,
                               fat.fat_size * 512) || !flash_cache_flush())
            return 0;
    /* the directory entry: read its sector, change 32 bytes, write it back */
    if (!fat_read_sector(fat.root_start + w->slot / 16, fat_sec))
        return 0;
    e = fat_sec + w->slot % 16 * 32;
    for (i = 0; i < 11; i++)
        e[i] = w->name[i];
    e[11] = 0x20;                           /* archive */
    for (i = 12; i < 32; i++)
        e[i] = 0;
    e[22] = 0x00; e[23] = 0x60;             /* 12:00:00 */
    e[24] = 0x5D; e[25] = 0x5D;             /* 2026-10-29: (46 << 9) | (10 << 5) | 29 */
    e[16] = e[24]; e[17] = e[25];           /* created */
    e[18] = e[24]; e[19] = e[25];           /* accessed */
    e[26] = w->first; e[27] = w->first >> 8;
    e[28] = w->size; e[29] = w->size >> 8; e[30] = w->size >> 16; e[31] = w->size >> 24;
    if (!flash_cache_write(FAT_DISK + (fat.root_start + w->slot / 16) * 512, fat_sec, 512)
            || !flash_cache_flush())
        return 0;
    fat_invalidate();
    return 1;
}
