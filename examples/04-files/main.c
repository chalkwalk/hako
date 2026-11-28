/* SPDX-License-Identifier: MIT */
/* 04 files: an app's own folder on the unit's disk, with FatFs (long names, folders, writes).
 *
 * An app lives in a folder of its own, FILES/FILES.APP, beside what it keeps: the launcher tells
 * it where (launch_home(): "1:/FILES"). Run from RAM there is no folder, so it uses its default.
 * It shows its folder's files, and SAVE counts in DATA/COUNT.TXT there.
 *
 * Rules for the internal disk ("1:", 8 MB): never write while the computer has it mounted
 * (msc.mounted: the computer caches the FAT and would undo the write), f_close() before
 * anything else reads the flash, and keep writes few: a flash erase stalls 50 ms (the audio
 * would drop out; this app has none). The Makefile links FatFs in: LIBS_04-files := fatfs. */
#include <stdio.h>
#define CON_Y0 40
#include "app.h"
#include "ffdisk.h"

static FATFS fs;
static char dir[LAUNCH_HOME_LEN] = "1:/FILES";

static void list(void)
{
    DIR d;
    FILINFO fi;
    char line[40];
    unsigned row = 2;
    con_line(1, dir, C_WHITE);
    if (f_opendir(&d, dir) != FR_OK) {
        con_line(row++, "no folder yet: SAVE makes it", C_GREY);
    } else {
        while (row < 10 && f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
            snprintf(line, sizeof line, "%-20.20s %s%lu", fi.fname, fi.fattrib & AM_DIR ? "dir " : "",
                     (unsigned long)fi.fsize);
            con_line(row++, line, C_YELLOW);
        }
        f_closedir(&d);
    }
    while (row < 10)
        con_line(row++, "", C_WHITE);
}

static void save(void)
{
    char path[64], buf[16];
    unsigned count = 0;
    UINT n = 0;
    FIL f;
    if (msc.mounted) {
        con_line(11, "eject the USB disk first", C_RED);
        return;
    }
    f_mkdir(dir);                           /* FR_EXIST if it is there: fine */
    snprintf(path, sizeof path, "%s/DATA", dir);
    f_mkdir(path);
    snprintf(path, sizeof path, "%s/DATA/COUNT.TXT", dir);
    if (f_open(&f, path, FA_READ) == FR_OK) {
        f_read(&f, buf, sizeof buf - 1, &n);
        f_close(&f);
    }
    buf[n] = 0;
    sscanf(buf, "%u", &count);
    n = snprintf(buf, sizeof buf, "%u\n", ++count);
    if (f_open(&f, path, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK || f_write(&f, buf, n, &n) != FR_OK
            || f_close(&f) != FR_OK) {
        con_line(11, "write failed", C_RED);
        return;
    }
    snprintf(path, sizeof path, "saved: count %u", count);
    con_line(11, path, C_GREEN);
    list();
}

int main(void)
{
    struct event e;

    app_begin();
    text(8, 8, "files", C_CYAN, C_BLACK);
    launch_home(dir, sizeof dir);           /* the launcher's word for our folder, if any */
    if (f_mount(&fs, "1:", 1) != FR_OK)
        app_halt("no FAT on the internal disk");
    list();
    con_line(12, "SAVE: count  MENU: list again", C_GREY);

    for (;;) {
        controls_scan();
        app_service();
        while (controls_event(&e))
            if (e.type == EV_BTN_DOWN && e.id == BTN_SAVE)
                save();
            else if (e.type == EV_BTN_DOWN && e.id == BTN_MENU)
                list();
        con_update(8);
        delay_ms(1);
    }
}
