/* SPDX-License-Identifier: MIT */
/* The launcher's side of an install over SysEx (appsysex.h) on the internal disk, drive "1:",
 * which the caller has mounted with FatFs (ffdisk.h). Apart from the launcher so the host tests
 * can run it on a disk image (tests/host/asxdisk_test.c).
 *
 * A path is as the protocol has it: NAME.APP (it goes into its own folder, NAME/) or
 * FOLDER/[SUB/...]FILE.EXT, already checked by asx_path_ok(). */
#ifndef ASXDISK_H
#define ASXDISK_H

#include <string.h>

/* "1:/" and the path on the disk: NAME.APP becomes NAME/NAME.APP */
static char *asxd_where(const char *path)
{
    static char where[4 + ASX_PATH_MAX + 10];
    strcpy(where, "1:/");
    if (!strchr(path, '/')) {
        strncat(where, path, strcspn(path, "."));
        strcat(where, "/");
    }
    strcat(where, path);
    return where;
}

/* The file written whole, its folders made as needed; or an error and no file left there: a
 * file cut short by a full disk would look installed (FR_DENIED: the disk is full). */
static FRESULT asxd_put(const char *path, const void *data, UINT size)
{
    char *p = asxd_where(path), *s;
    FIL f;
    UINT w;
    FRESULT r;
    for (s = strchr(p + 3, '/'); s; s = strchr(s + 1, '/')) {
        *s = 0;
        f_mkdir(p);                         /* FR_EXIST if it is there */
        *s = '/';
    }
    r = f_open(&f, p, FA_CREATE_ALWAYS | FA_WRITE);
    if (r != FR_OK)
        return r;
    r = f_write(&f, data, size, &w);
    if (r == FR_OK && w != size)
        r = FR_DENIED;
    if (f_close(&f) != FR_OK && r == FR_OK)
        r = FR_DISK_ERR;
    if (r != FR_OK)
        f_unlink(p);
    return r;
}

/* The disk's free space in KB and its cluster in bytes (what each file is rounded up to). */
static FRESULT asxd_free(uint32_t *kb, uint32_t *cluster)
{
    FATFS *f;
    DWORD n;
    FRESULT r = f_getfree("1:", &n, &f);
    if (r == FR_OK)
        *kb = (uint32_t)n * f->csize / 2, *cluster = (uint32_t)f->csize * 512;    /* (512-byte sectors) */
    return r;
}

/* The bytes a file on the disk takes now, in whole clusters: what writing it again gives back
 * first. 0 if it isn't there. The path as on the disk (FOLDER/NAME.APP for an app). */
static uint32_t asxd_taken(const char *path)
{
    FILINFO fi;
    uint32_t kb, c;
    if (asxd_free(&kb, &c) != FR_OK || f_stat(asxd_where(path), &fi) != FR_OK || fi.fattrib & AM_DIR)
        return 0;
    return ((uint32_t)fi.fsize + c - 1) / c * c;
}

#endif
