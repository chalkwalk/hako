/* SPDX-License-Identifier: MIT */
/* The launcher: several apps on the unit, one menu. Copied to the USB disk as APP.BIN, the
 * flashed loader starts it; it starts the apps, which are NAME.APP files in the disk's root
 * (the same format as APP.BIN: `hako pack`, linked at 0xC1800000). The launcher itself
 * is linked at 0xC3F00000, the top 1 MB of DDR (GAPP_ORIGIN_launcher in the Makefile; the loader takes it there
 * since v0.1.3), so apps get one block below it and loading one does not overwrite it.
 *
 * At power-on it starts the default app (LAUNCH.TXT, the last one picked), unless MENU is
 * held or there is none; then the menu: TYPE encoder or UP/DOWN to choose, OK to start.
 * From an app that uses reload.h, three quick clicks of the power button come back here
 * (launch.h's mailbox says so). While the menu shows, the disk is served to the computer
 * (usbmsc.h): copy NAME.APP files over, eject, and the list is read again. An app can also
 * come over USB MIDI as SysEx (appsysex.h, `hako run` or tools/web/sendapp.html) and run from
 * RAM without being copied to the disk, or be installed: written to the disk as NAME.APP
 * (into NAME/) or a file in an app's folder (FatFs).
 *
 * An app's own folder (2026-11-18): an app may be a folder, a bundle, holding its NAME.APP
 * and everything of its own (SYNTH/: SYNTH.APP, its sounds, DATA/ for its songs and settings). The list
 * shows such a folder by its name (8.3 on the internal disk), one app a folder; NAME.APP files in a
 * root still list as before. Starting one, the launcher tells the app its file (launch.h's home
 * record, "1:/SYNTH/SYNTH.APP"), and the app keeps to its folder: a convenience, not a wall. MINUS on
 * a folder, then OK, empties its DATA/: the app as it came, its songs and settings gone.
 *
 * A USB stick (2026-11-17: apps and assets on a stick, the internal disk being 8 MB): with
 * no computer on the port, the port turns host (usbhost.h's auto) and the
 * stick's *.APP are listed after the internal disk's, marked `usb`; OK starts one, LAUNCH.TXT may
 * name it (`0:NAME.APP`), and an app runs from it as from the disk. A computer on the port keeps
 * the device (the disk, MIDI, SysEx) as before. Power-on with an internal default is unchanged:
 * it starts before USB is touched, so a fault here can't stop the default app. */
#include <string.h>
#define PLLC0_RSTYPE    0x01C110E4          /* PLL controller 0: the last reset's cause (POR, XWRST, PLLSWRST) */
#include "lcd.h"
#include "text.h"
#include "logo.h"
#include "controls.h"
static unsigned usb_dev_mode = 2u;          /* the device forced until the menu turns auto on */
#define USB_DEV_OTGMODE usb_dev_mode
#define APP_USB_DUAL                        /* the device for a computer, the host for a stick */
static unsigned usbh_host_role;             /* 1: the port is the host's (usbhost.h) */
#define USB_MSC
#include "usbmidi.h"
#include "spiflash.h"
#include "fat.h"
#include "spiflash_wr.h"
#include "fatw.h"
#include "usbmsc.h"
#include "usbhost.h"
#include "ffdisk.h"
#include "launch.h"
#include "appsysex.h"
#include "lz4.h"
#include "audio_dma.h"                     /* an app's audio DMA forgotten at start */

#define LINE(n)         (2 + 18 * (n))
#define LIST_FIRST      2                   /* the list: lines 2 to 13 */
#define LIST_LINES      12
#define MAX_APPS        64
#define APP_LOW         0xC1800000u         /* where apps load (sdk/gcc/app.ld) ... */
#define APP_HIGH        0xC3F00000u         /* ... up to the launcher itself (39 MB) */

/* C674x cache control: write back and invalidate everything before running new code */
#define L2WBINV         0x01845004
#define L1PINV          0x01845028
#define L1DWBINV        0x01845044

#define NAME_LEN        32
static char apps[MAX_APPS][NAME_LEN];       /* "NAME.APP", "SYNTH/SYNTH.APP"; "0:/NAME.APP", "0:/SYNTH/SYNTH.APP" on the stick */
static uint32_t app_size[MAX_APPS];
static unsigned napps, sel, top;
static char back[16];                       /* an app to go back to as it was (launch.h, sdk/resume.h): first in the list */
#define BACK            (back[0] != 0)      /* the list's line 0 is it */
#define NITEMS          (napps + BACK)
static char def[NAME_LEN];                  /* the default app, from LAUNCH.TXT */
static uint8_t buf[1024];
static unsigned app_usb_up;                 /* usb_init done (the menu's; power-on's default runs before) */
static struct asx asx;
static unsigned note_shown;                 /* line 14 holds why the last app stopped: till a key */

static uint32_t crc_table[256];

static uint32_t crc_add(uint32_t crc, const uint8_t *p, uint32_t n)
{
    unsigned i, k;
    if (!crc_table[1])
        for (i = 0; i < 256; i++) {
            uint32_t c = i;
            for (k = 0; k < 8; k++)
                c = c & 1 ? 0xEDB88320u ^ c >> 1 : c >> 1;
            crc_table[i] = c;
        }
    crc = ~crc;
    while (n--)
        crc = crc_table[(crc ^ *p++) & 0xFF] ^ crc >> 8;
    return ~crc;
}

static void cache_sync(void)
{
    REG32(L1DWBINV) = 1;
    while (REG32(L1DWBINV) & 1)
        ;
    REG32(L2WBINV) = 1;
    while (REG32(L2WBINV) & 1)
        ;
    REG32(L1PINV) = 1;
    while (REG32(L1PINV) & 1)
        ;
}

static const char *last_status;             /* for OPEN's NAK: why run() came back */
static void status(const char *s, uint16_t colour)
{
    last_status = s;
    fill(0, LINE(15), W, 15, C_BLACK);
    text(8, LINE(15), s, colour, C_BLACK);
}

/* The entry just added, into its place among those from `from` on (sorted by name) */
static void sort_last(unsigned from)
{
    unsigned j;
    for (j = napps++; j > from && strcmp(apps[j - 1], apps[j]) > 0; j--) {
        char t[NAME_LEN];
        uint32_t s = app_size[j];
        memcpy(t, apps[j], NAME_LEN); memcpy(apps[j], apps[j - 1], NAME_LEN); memcpy(apps[j - 1], t, NAME_LEN);
        app_size[j] = app_size[j - 1]; app_size[j - 1] = s;
    }
}

/* An entry's name in the list: a folder's name, or the file's */
static const char *app_label(const char *e, char *out)
{
    const char *p = !strncmp(e, "0:/", 3) ? e + 3 : e, *slash = strchr(p, '/');
    unsigned n = slash ? (unsigned)(slash - p) : strlen(p);
    memcpy(out, p, n), out[n] = 0;
    return out;
}

/* A folder's app (FatFs): its first *.APP, as "<dir>/NAME.APP" into apps[], sorted from `first` */
static void add_folder_app(const char *dir, unsigned first)
{
    DIR d;
    FILINFO fi;
    if (napps < MAX_APPS && f_findfirst(&d, &fi, dir, "*.APP") == FR_OK) {
        if (fi.fname[0] && !(fi.fattrib & AM_DIR) && strlen(dir) + 1 + strlen(fi.fname) < NAME_LEN) {
            strcpy(apps[napps], dir), strcat(apps[napps], "/"), strcat(apps[napps], fi.fname);
            app_size[napps] = (uint32_t)fi.fsize;
            sort_last(first);
        }
        f_closedir(&d);
    }
}

/* The stick (drive 0:, ffdisk.h over usbhost.h): its root's *.APP and its folders' apps, after
 * the internal disk's */
static FATFS stick_fs;
static int stick_in(void) { return !(disk_status(0) & STA_NODISK); }
static void scan_stick(void)
{
    DIR d;
    FILINFO fi;
    char dir[NAME_LEN];
    unsigned first = napps;
    if (!stick_in() || f_mount(&stick_fs, "0:", 1) != FR_OK || f_opendir(&d, "0:/") != FR_OK)
        return;
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0] && napps < MAX_APPS) {
        unsigned n = strlen(fi.fname);
        if (fi.fattrib & (AM_HID | AM_SYS) || fi.fname[0] == '.')
            continue;
        if (fi.fattrib & AM_DIR) {
            if (n + 4 < NAME_LEN - 13) {
                strcpy(dir, "0:/"), strcat(dir, fi.fname);
                add_folder_app(dir, first);
            }
        } else if (n > 4 && !strcmp(fi.fname + n - 4, ".APP") && n + 3 < NAME_LEN) {
            strcpy(apps[napps], "0:/"), strcat(apps[napps], fi.fname);
            app_size[napps] = (uint32_t)fi.fsize;
            sort_last(first);
        }
    }
    f_closedir(&d);
}

/* A folder in the internal disk's root (fat.h, 8.3): its first *.APP */
static void scan_folder(const uint8_t *e)
{
    uint8_t f[32];
    char dir[13], name[13];
    unsigned i, first = fat_le16(e + 26);
    fat_name(e, dir);
    for (i = 0; first && fat_sub_entry(first, i, f); i++) {
        if (f[0] == 0xE5 || f[0] == '.' || f[11] & 0x18 || memcmp(f + 8, "APP", 3))
            continue;
        fat_name(f, name);
        strcpy(apps[napps], dir), strcat(apps[napps], "/"), strcat(apps[napps], name);
        app_size[napps] = fat_le32(f + 28);
        sort_last(0);
        return;
    }
}

/* The *.APP files in the root and the folders' apps, sorted by name, then the stick's; and
 * LAUNCH.TXT. */
static void scan(void)
{
    uint8_t e[32];
    struct fat_file f;
    unsigned i;
    int n;
    napps = 0;
    fat_invalidate();
    if (fat_mount() != 0)
        return;
    for (i = 0; fat_root_entry(i, e) && e[0]; i++) {
        if (e[0] == 0xE5 || e[0] == '.' || e[11] & 0x08 || napps == MAX_APPS)
            continue;                       /* deleted, a label or long-name part */
        if (e[11] & 0x10)
            scan_folder(e);                 /* a folder: its app */
        else if (!memcmp(e + 8, "APP", 3)) {
            fat_name(e, apps[napps]);
            app_size[napps] = fat_le32(e + 28);
            sort_last(0);
        }
    }
    scan_stick();
    def[0] = 0;
    if (fat_open("LAUNCH.TXT", &f) && (n = fat_read(&f, buf, 512)) > 0) {
        for (i = 0; i < NAME_LEN - 1 && i < (unsigned)n && buf[i] > ' '; i++)
            def[i] = buf[i];
        def[i] = 0;
    }
    if (sel >= NITEMS)
        sel = 0;
}

static void draw_list(void)
{
    unsigned i;
    if (sel < top)
        top = sel;
    if (sel >= top + LIST_LINES)
        top = sel - LIST_LINES + 1;
    for (i = 0; i < LIST_LINES; i++) {
        unsigned k = top + i, y = LINE(LIST_FIRST + i), x;
        uint16_t bg = k == sel && k < NITEMS ? C_BLUE : C_BLACK;
        fill(0, y - 1, W, 17, bg);
        if (k >= NITEMS)
            continue;
        if (BACK && k == 0) {               /* the app left by three clicks, as it was */
            x = text(8, y, "< back to ", C_GREEN, bg);
            text(x, y, back, C_GREEN, bg);
            continue;
        }
        k -= BACK;
        {
            char l[NAME_LEN];
            if (!strncmp(apps[k], "0:", 2)) {   /* the stick's */
                x = text(8, y, app_label(apps[k], l), C_CYAN, bg);
                x = text(x, y, " usb", C_GREY, bg);
            } else
                x = text(8, y, app_label(apps[k], l), C_WHITE, bg);
        }
        if (!strcmp(apps[k], def))
            text(x, y, " *", C_YELLOW, bg);
        x = text(150, y, "", C_GREY, bg);
        x = text_dec(x, y, (app_size[k] + 1023) / 1024, C_GREY, bg);
        text(x, y, " KB", C_GREY, bg);
    }
    if (!NITEMS)
        text(8, LINE(LIST_FIRST), "no apps on the disk", C_GREY, C_BLACK);
}

/* LAUNCH.TXT := name, unless it already says so or the computer has the disk */
static void save_default(const char *name)
{
    struct fatw_file w;
    if (!strcmp(def, name) || msc.mounted)
        return;
    fat_invalidate();
    if (fat_mount() == 0 && fatw_begin() == 0 && fatw_create("LAUNCH.TXT", &w)
            && fatw_write(&w, (const uint8_t *)name, strlen(name)) && fatw_close(&w))
        strcpy(def, name);
}

/* Load NAME.APP and start it; returns only if it cannot be started (with a message). Format 2
 * (`hako pack --lz4`, 2026-11-11): the block as LZ4, the header's +0x18 its length; read to the
 * top of the apps' room, above where it goes, then unpacked there, and the CRC is the block's
 * as for format 1. APP.BIN, which the flashed loader reads, stays format 1. */
/* An app's file, from the internal disk (fat.h: "NAME.APP", "SYNTH/SYNTH.APP") or the stick
 * ("0:/SYNTH/SYNTH.APP", FatFs) */
static struct fat_file app_ff;
static FIL app_fil;
static int app_on_stick;
static void k_hex2(char *s, unsigned v)     /* two hex digits on the end of s */
{
    static const char hex[] = "0123456789ABCDEF";
    unsigned k = strlen(s);
    s[k++] = hex[v >> 4 & 15], s[k++] = hex[v & 15], s[k] = 0;
}
static int app_open(const char *name, uint32_t *len)
{
    app_on_stick = !strncmp(name, "0:", 2);
    if (app_on_stick) {
        if (!stick_in() || f_mount(&stick_fs, "0:", 1) != FR_OK || f_open(&app_fil, name, FA_READ) != FR_OK)
            return 0;
        *len = (uint32_t)f_size(&app_fil);
        return 1;
    }
    fat_invalidate();
    if (fat_mount() != 0 || !fat_open(name, &app_ff))
        return 0;
    *len = app_ff.size;
    return 1;
}
static int app_read(void *dst, unsigned n)  /* bytes read; < 0 an error */
{
    UINT got;
    if (!app_on_stick)
        return fat_read(&app_ff, dst, n);
    return f_read(&app_fil, dst, n, &got) == FR_OK ? (int)got : -1;
}

/* A stick app that came in wrong (2026-11-18: "CRC mismatch" with no USB error, once an app had
 * run): read it again, and the internal disk's copy at the same path if there is one, into the top of the apps' room;
 * compare each with what came in. Line 14, till a key: "re" the second read, "in" the internal
 * copy; each the 512-byte blocks that differ and where the first is ("re 0s": the same twice). */
static unsigned diag_cmp(const uint8_t *a, const uint8_t *b, unsigned n, unsigned *first)
{
    unsigned i, blocks = 0;
    *first = 0;
    for (i = 0; i < n; i += 512) {
        unsigned k = n - i < 512 ? n - i : 512, j;
        for (j = 0; j < k && a[i + j] == b[i + j]; j++)
            ;
        if (j < k && !blocks++)
            *first = i + j;
    }
    return blocks;
}
static int diag_read(const char *name, uint8_t *dst, uint32_t want)
{
    uint32_t len;
    int n;
    if (!app_open(name, &len) || len != want)
        return 0;
    while ((n = app_read(dst, 64 * 1024)) > 0) {
        dst += n;
        power_poll();
    }
    return n == 0;
}
static void diag_hex6(char *s, unsigned v)
{
    k_hex2(s, v >> 16), k_hex2(s, v >> 8), k_hex2(s, v);
}
static void stick_compare(const char *name, const uint8_t *raw, uint32_t len)
{
    static char line[40];
    char d[12];
    unsigned first, nb;
    uint8_t *tmp = (uint8_t *)((APP_HIGH - len) & ~63u);
    if ((uint32_t)tmp < (uint32_t)raw + len - 32)
        return;
    strcpy(line, "re ");
    if (!diag_read(name, tmp, len))
        strcat(line, "err");
    else {
        nb = diag_cmp(raw, tmp + 32, len - 32, &first);
        strcat(line, fmt_dec(d, nb, 0));
        strcat(line, "s");
        if (nb)
            strcat(line, " @"), diag_hex6(line, first);
    }
    strcat(line, " in ");
    if (strncmp(name, "0:/", 3) || !diag_read(name + 3, tmp, len))
        strcat(line, "-");
    else {
        nb = diag_cmp(raw, tmp + 32, len - 32, &first);
        strcat(line, fmt_dec(d, nb, 0));
        strcat(line, "s");
        if (nb)
            strcat(line, " @"), diag_hex6(line, first);
    }
    fill(0, LINE(14), W, 15, C_BLACK);
    text(8, LINE(14), line, C_RED, C_BLACK);
    note_shown = 1;
}

/* The port let go before an app starts: it sets USB up its own way */
static void port_off(void)
{
    if (usbh_host_role)
        usbhost_stop(), usbh_host_role = 0;
    else
        usb_disconnect();
}

static void run(const char *name)
{
    uint32_t len = 0;
    uint32_t addr, size, entry, want, fmt, packed = 0;
    uint8_t *dst, *to;
    unsigned i;
    int n;
    status("loading", C_WHITE);
    text(70, LINE(15), name, C_YELLOW, C_BLACK);
    BOOT_STEP(40);                          /* (40-47: how far a load got, for the hang line) */
    if (!app_open(name, &len)) {
        status(app_on_stick && !stick_in() ? "no USB stick" : "not found", C_RED);
        return;
    }
    BOOT_STEP(41);
    n = app_read(buf, sizeof buf);
    fmt = n >= 32 ? fat_le32(buf + 4) : 0;
    if (n < 32 || memcmp(buf, "eapp", 4) || (fmt != 1 && fmt != 2)) {
        status("not an app (hako pack)", C_RED);
        return;
    }
    addr = fat_le32(buf + 8);
    size = fat_le32(buf + 12);
    entry = fat_le32(buf + 16);
    want = fat_le32(buf + 20);
    if (fmt == 2)
        packed = fat_le32(buf + 24);
    if (addr < APP_LOW || size > APP_HIGH - addr || entry < addr || entry - addr >= size
            || len != 32 + (fmt == 2 ? packed : size)
            || (fmt == 2 && (!packed || packed > APP_HIGH - addr - size))) {
        status("bad address, size or entry", C_RED);
        return;
    }
    BOOT_STEP(42);
    launch_resume_clear();                  /* its memory is about to be another's */
    back[0] = 0;
    {                                       /* the mailbox: the file's name; the home record: where */
        const char *base = strrchr(name, '/'), *p = !strncmp(name, "0:/", 3) ? name + 3 : name;
        static char home[LAUNCH_HOME_LEN];
        launch_write(LAUNCH_NONE, base ? base + 1 : name, buf);    /* the header, for reload.h */
        strcpy(home, p == name ? "1:/" : "0:/");   /* (one in a root: the app finds no folder in it) */
        strcat(home, p);
        launch_home_set(home);
    }
    /* a packed app is read in just above where it unpacks to, in what will be its .noinit: not
     * at the top of the block, where an app may keep memory across starts (a sample bank, say) */
    to = (uint8_t *)(fmt == 2 ? (addr + size + 7) & ~7u : addr);
    if (fmt == 2 && packed > APP_HIGH - (uint32_t)to) {
        status("bad address, size or entry", C_RED);
        return;
    }
    dst = to;
    for (i = 32; i < (unsigned)n; i++)
        *dst++ = buf[i];
    while ((n = app_read(dst, 64 * 1024)) > 0) {
        dst += n;
        power_poll();
        if (app_usb_up && !usbh_host_role)
            usb_poll();
    }
    BOOT_STEP(43);
    if (n >= 0 && fmt == 2 && lz4_decode(to, packed, (uint8_t *)addr, size) != size) {
        status("not unpacked: damaged", C_RED);
        if (app_on_stick)
            stick_compare(name, to, len);
        return;
    }
    BOOT_STEP(44);
    if (n < 0 || crc_add(0, (const uint8_t *)addr, size) != want) {
        static char why[40];                /* (a stick: what its driver saw, sdk/usbhost.h) */
        static const char hex[] = "0123456789ABCDEF";
        char d[12];
        unsigned c = usbh_fail_csrl;
        strcpy(why, n < 0 ? "read error" : "CRC mismatch");
        if (app_on_stick) {
            unsigned k;
            strcat(why, n < 0 && c ? " rx " : " nak ");
            if (n < 0 && c) {
                k = strlen(why);
                why[k++] = hex[c >> 4 & 15], why[k++] = hex[c & 15], why[k] = 0;
                strcat(why, " iv ");
                strcat(why, fmt_dec(d, usbh_fail_iv, 0));
                strcat(why, " nak ");
            }
            strcat(why, fmt_dec(d, musb_elz_nakto, 0));
        }
        status(why, C_RED);
        if (app_on_stick) {                 /* line 14 (till a key): the port and the stick */
            static char more[40];
            /* errors asked again, the port's speed and session, the stick's comings and goings */
            strcpy(more, "err ");
            strcat(more, fmt_dec(d, musb_elz_rxerr, 0));
            strcat(more, USB_R8(USB_POWER) & 0x10 ? " hs dc " : " fs dc ");
            k_hex2(more, USBH_DEVCTL);
            strcat(more, " in ");
            strcat(more, fmt_dec(d, usbh.attaches, 0));
            strcat(more, " out ");
            strcat(more, fmt_dec(d, usbh.detaches, 0));
            strcat(more, " rt ");
            strcat(more, fmt_dec(d, usbh_msc_retries, 0));
            fill(0, LINE(14), W, 15, C_BLACK);
            text(8, LINE(14), more, C_RED, C_BLACK);
            note_shown = 1;
            if (n >= 0)                     /* wrong bytes, no error: which, and is it the same twice */
                stick_compare(name, to, len);
        }
        return;
    }
    save_default(name);                     /* the default moves only to an app that loaded */
    BOOT_STEP(45);
    port_off();                             /* the app sets USB up its own way */
    BOOT_STEP(46);
    delay_ms(20);
    cache_sync();
    BOOT_STEP(47);
    ((void (*)(void))entry)();
}

/* FREE over SysEx: the internal disk's free space in KB, so a page can say a set of files won't
 * fit before it sends one (launcher 8). Sectors are 512 bytes (FF_MAX_SS). */
static void free_space(void)
{
    static FATFS fs;
    FATFS *f;
    DWORD clusters;
    if (msc.mounted) {                      /* the computer caches the FAT */
        asx_nak(&asx, 11, "eject the USB disk first");
        return;
    }
    if (f_mount(&fs, "1:", 1) != FR_OK || f_getfree("1:", &clusters, &f) != FR_OK)
        asx_nak(&asx, 12, "the disk can't be read");
    else
        asx_free(&asx, (uint32_t)clusters * f->csize / 2);
    f_unmount("1:");
}

/* A file that came over SysEx (asx.path, asx.size bytes at asx.addr) onto the disk. */
static void install(void)
{
    static FATFS fs;
    static char path[4 + ASX_PATH_MAX];    /* "1:/" and the path */
    FIL f;
    UINT w;
    FRESULT r;
    if (msc.mounted) {                      /* the computer caches the FAT */
        asx_nak(&asx, 11, "eject the USB disk first");
        return;
    }
    f_mount(&fs, "1:", 1);
    strcpy(path, "1:/");
    if (strchr(asx.path, '/')) {            /* a file in an app's folder: its folders made as needed */
        char *s;
        strcat(path, asx.path);
        for (s = strchr(path + 3, '/'); s; s = strchr(s + 1, '/')) {
            *s = 0;
            f_mkdir(path);                  /* FR_EXIST if it is there */
            *s = '/';
        }
    } else {                                /* NAME.APP into its own folder, NAME/ */
        strncat(path, asx.path, strcspn(asx.path, "."));
        f_mkdir(path);
        strcat(path, "/");
        strcat(path, asx.path);
    }
    r = f_open(&f, path, FA_CREATE_ALWAYS | FA_WRITE);
    if (r == FR_OK) {
        r = f_write(&f, (const void *)asx.addr, asx.size, &w);
        if (r == FR_OK && w != asx.size)
            r = FR_DENIED;                  /* the disk is full */
        if (f_close(&f) != FR_OK && r == FR_OK)
            r = FR_DISK_ERR;
    }
    f_unmount("1:");
    if (r != FR_OK) {
        asx_nak(&asx, 12, r == FR_DENIED ? "disk full" : "write failed");
        return;
    }
    asx.size = 0;
    asx_ack(&asx, 0);
    scan();                                 /* fat.h reads the flash again */
    draw_list();
}

/* A folder emptied and removed (path: a buffer of n, given back as it came) */
static FRESULT rm_tree(char *path, unsigned n)
{
    DIR d;
    FILINFO fi;
    FRESULT r;
    unsigned len = strlen(path);
    if ((r = f_opendir(&d, path)) != FR_OK)
        return r;
    while ((r = f_readdir(&d, &fi)) == FR_OK && fi.fname[0]) {
        if (len + 1 + strlen(fi.fname) >= n) {
            r = FR_INVALID_NAME;
            break;
        }
        path[len] = '/';
        strcpy(path + len + 1, fi.fname);
        r = fi.fattrib & AM_DIR ? rm_tree(path, n) : f_unlink(path);
        path[len] = 0;
        if (r != FR_OK)
            break;
    }
    f_closedir(&d);
    return r == FR_OK ? f_unlink(path) : r;
}

/* MINUS then OK on an app in a folder: its DATA/ gone (its songs and settings), the app as it came.
 * Not while the computer has the internal disk (it caches the FAT). */
static void reset_data(const char *e)
{
    static FATFS fs;
    static char path[96];
    const char *p = !strncmp(e, "0:/", 3) ? e + 3 : e;
    int stick = p != e;
    FRESULT r;
    if (!stick && msc.mounted) {
        status("eject the USB disk first", C_RED);
        return;
    }
    strcpy(path, stick ? "0:/" : "1:/");
    strncat(path, p, strcspn(p, "/"));
    strcat(path, "/DATA");
    if (!stick)
        f_mount(&fs, "1:", 1);
    else if (!stick_in() || f_mount(&stick_fs, "0:", 1) != FR_OK) {
        status("no USB stick", C_RED);
        return;
    }
    launch_resume_clear();                  /* (an app left as it was would write it back) */
    back[0] = 0;
    sel = 0;
    r = rm_tree(path, sizeof path);
    if (!stick)
        f_unmount("1:");
    scan();                                 /* fat.h reads the flash again */
    draw_list();
    status(r == FR_OK ? "its data reset" : r == FR_NO_PATH ? "no data to reset" : "reset failed",
           r == FR_OK || r == FR_NO_PATH ? C_GREEN : C_RED);
}

/* Back to the app left by three clicks, as it was: its memory is untouched (nothing has been
 * loaded since: run() and SysEx clear the record first). It sets itself up again (resume.h). */
static void resume(void)
{
    uint32_t entry = launch_res->entry;
    if (!launch_resumable()) {
        back[0] = 0;
        status("can't go back: run it again", C_RED);
        return;
    }
    launch_write(LAUNCH_NONE, back, 0);     /* its name again, for reload.h (the header kept) */
    port_off();                             /* the app sets USB up its own way */
    delay_ms(20);
    cache_sync();
    ((void (*)(void))entry)();
}

/* OPEN NAME.APP: the root's, else the first listed in a folder (the internal disk's first) */
static const char *open_name(const char *name)
{
    unsigned i;
    for (i = 0; i < napps; i++)
        if (!strcmp(apps[i], name))
            return apps[i];
    for (i = 0; i < napps; i++) {
        const char *b = strrchr(apps[i], '/');
        if (b && !strcmp(b + 1, name))
            return apps[i];
    }
    return name;
}

/* MIDI from the computer: an app as SysEx. Starts it when it has all come and checks. */
static void sysex_poll(void)
{
    uint8_t m[3];
    unsigned n, i, r;
    static uint32_t shown;
    while ((n = midi_read(m)))
        for (i = 0; i < n; i++) {
            r = asx_byte(&asx, m[i]);
            if (asx.got && BACK) {          /* an app coming into the apps' memory: no going back */
                launch_resume_clear();
                back[0] = 0;
                sel = 0;
                draw_list();
            }
            if (r == ASX_NONE)
                continue;
            if (r == ASX_SAVE) {
                status("installing", C_WHITE);
                text(100, LINE(15), asx.path, C_YELLOW, C_BLACK);
                install();
            } else if (r == ASX_FREE)
                free_space();
            while (!midi_send_sysex(asx.reply, asx.reply_len) && usb.config) {
                midi_flush();
                usb_poll();
            }
            midi_flush();
            if (r == ASX_SAVE && asx.reply[5] == ASX_R_ACK) {
                status("installed", C_GREEN);
                text(100, LINE(15), asx.path, C_YELLOW, C_BLACK);
            } else if (asx.reply[5] == ASX_R_NAK) {
                char why[40];
                unsigned k;
                for (k = 0; k < sizeof why - 1 && asx.reply[7 + k] != 0xF7; k++)
                    why[k] = asx.reply[7 + k];
                why[k] = 0;
                status(why, C_RED);
            } else if (asx.got != shown || asx.got == 0) {
                char line[40], d[12];
                shown = asx.got;
                strcpy(line, "MIDI: ");
                strcat(line, fmt_dec(d, asx.got >> 10, 0));
                strcat(line, " of ");
                strcat(line, fmt_dec(d, asx.size >> 10, 0));
                strcat(line, " KB");
                status(line, C_CYAN);
            }
            if (r == ASX_RUN_FILE) {        /* OPEN: as if picked in the menu, over USB */
                uint32_t t0 = TSCL;
                while (midi_tx_len && TSCL - t0 < 50 * CYCLES_PER_MS) {    /* the ACK out */
                    usb_poll();
                    midi_flush();
                }
                if (msc.mounted)            /* the computer caches the FAT: it may be mid-copy */
                    status("eject the USB disk first", C_RED);
                else if (!strcmp(asx.path, "(BACK)"))
                    resume();               /* (back only if it can't: its message shown) */
                else                        /* (not made the default: a test's pick isn't the player's) */
                    run(open_name(asx.path));   /* back only if it can't start (its message shown) */
                asx_nak(&asx, 13, last_status ? last_status : "not started");
                while (!midi_send_sysex(asx.reply, asx.reply_len) && usb.config) {
                    midi_flush();
                    usb_poll();
                }
                midi_flush();
            }
            if (r == ASX_START) {
                uint32_t t0 = TSCL;
                while (midi_tx_len && TSCL - t0 < 50 * CYCLES_PER_MS) {    /* the last ACK out */
                    usb_poll();
                    midi_flush();
                }
                launch_write(LAUNCH_NONE, "(MIDI)", asx.hdr);
                launch_home_set(0);         /* (in RAM: no folder; the app's default) */
                wd_start(8);                /* watchdog.h: if it hangs, back here (testing) */
                port_off();
                delay_ms(20);
                cache_sync();
                ((void (*)(void))asx.entry)();
            }
        }
}

static int menu_held(void)                  /* MENU held at power-on (scan all rows) */
{
    struct event e;
    unsigned i, held = 0;
    for (i = 0; i < 40; i++) {
        controls_scan();
        delay_ms(1);
        while (controls_event(&e))
            if (e.type == EV_BTN_DOWN && e.id == BTN_MENU)
                held = 1;
    }
    return held;
}

int main(void)
{
    uint32_t app_step = *(volatile uint32_t *)BOOT_STEP_ADDR;  /* how far the last app got (sdk/cc.h), before ours */
    uint32_t app_pc = *(volatile uint32_t *)BOOT_PC_ADDR;      /* and where the soft restart found it */
    struct event e;
    unsigned want_menu, was_reset = 0, rescued = 0, ejected = 0, writes = 0, t_scan;

    BOOT_STEP(1);                           /* sdk/cc.h: how far start-up got */
    audio_dma_forget();                     /* an app's audio DMA, left set up, would write into the next */
    board_init();
    BOOT_STEP(2);
    lcd_init();
    BOOT_STEP(3);
    fill(0, 0, W, H, C_BLACK);
    backlight_on(127);
    BOOT_STEP(4);
    controls_init();
    spiflash_init();
    launch_loader_entry();                  /* notes the loader's entry for apps' start-up guard */
    BOOT_STEP(5);
    logo_show();                            /* while the default app loads, most starts */
    scan();
    BOOT_STEP(6);

    if (launch_valid() && launch_box->cmd == LAUNCH_RUN) {
        char name[LAUNCH_HOME_LEN];         /* an app was replaced: start the new one */
        if (!launch_home_file(name, sizeof name))
            launch_running(name);           /* (a launcher from before the record) */
        else if (!strncmp(name, "1:/", 3))
            memmove(name, name + 3, sizeof name - 3);
        run(name);
    }
    want_menu = launch_valid() && launch_box->cmd == LAUNCH_MENU;
    if (launch_valid() && launch_box->cmd == LAUNCH_NONE && (!strcmp((const char *)launch_box->name, "(MIDI)")
                                                          || !strcmp((const char *)launch_box->name, "(RESCUE)"))) {
        rescued = !strcmp((const char *)launch_box->name, "(RESCUE)");
        /* the mailbox still says an app sent over MIDI is running: it was reset (the
         * watchdog), so the menu, where the computer can send the next one; not the default */
        want_menu = 1;
        was_reset = 1;
    }
    if (want_menu && launch_resumable()) {  /* three clicks from an app that can be resumed */
        strcpy(back, launch_resumable());
        sel = 0;
    } else
        launch_resume_clear();              /* (power-on, a reset: whatever was there is gone) */
    launch_write(LAUNCH_NONE, "", 0);
    BOOT_STEP(7);
    if (!want_menu && !menu_held() && def[0]) {
        if (!strncmp(def, "0:", 2)) {       /* the default on a stick: the host first, up to 3 s */
            uint32_t t0 = TSCL;
            usb_init(), app_usb_up = 1;
            usb_dev_mode = 0, usbh_set_mode(0), usbhost_auto(1);
            while (!stick_in() && TSCL - t0 < 3000u * CYCLES_PER_MS) {
                usbhost_poll();
                if (!usbh_host_role)
                    usb_poll();
                power_poll();
            }
            scan();
        }
        run(def);                           /* power-on: the default app */
    }

    logo_clear();                           /* the menu after all (run()'s message stays) */
    {
        unsigned x = text(8, LINE(0), "Hako", C_CYAN, C_BLACK);
        text(x, LINE(0), " " HAKO_VERSION, BGR565(140, 140, 140), C_BLACK);
    }
    asx_init(&asx, APP_LOW, APP_HIGH);
    BOOT_STEP(8);
    if (!app_usb_up)
        usb_init(), app_usb_up = 1;
    usb_dev_mode = 0, usbh_set_mode(0);     /* ID mode: a computer's 5 V shows as it is */
    usbhost_auto(1);                        /* no computer: the host, for a stick */
    BOOT_STEP(9);
    draw_list();
    text(8, LINE(16), "OK start  TYPE choose  - reset", C_GREY, C_BLACK);
    if (was_reset) {                        /* RSTYPE: what reset the chip [bits unverified] */
        static const char hex[] = "0123456789ABCDEF";
        char line[40] = "reset: MIDI app stopped (RSTYPE ";
        if (rescued)
            strcpy(line, "app hung: stopped (RSTYPE ");   /* from the disk or MIDI; 34 a line */
        uint32_t v = REG32(PLLC0_RSTYPE);
        unsigned k = strlen(line);
        line[k++] = hex[v >> 4 & 15], line[k++] = hex[v & 15], line[k++] = ')', line[k] = 0;
        if (rescued) {                      /* the app's last BOOT_STEP: where it hung */
            char d[12];
            unsigned b;
            strcpy(line, "app hung: step ");
            strcat(line, fmt_dec(d, app_step < 100000 ? app_step : 99999, 0));
            strcat(line, " at ");
            k = strlen(line);
            for (b = 0; b < 8; b++)
                line[k++] = hex[app_pc >> (28 - 4 * b) & 15];
            line[k] = 0;
        }
        /* on a line of its own till a key: the status line is soon another's (a stick listed),
         * and it was missed there (2026-11-18) */
        text(8, LINE(14), line, C_YELLOW, C_BLACK);
        note_shown = 1;
    }
    if (!was_reset)
        status("USB disk: copy an app's folder, eject", C_GREY);
    t_scan = TSCL;
    BOOT_STEP(10);
    for (;;) {
        static int stick_was;
        usbhost_poll();                     /* auto's changes of role, and the host's work */
        if (!usbh_host_role) {
            usb_poll();
            msc_poll(500);
            sysex_poll();
        }
        if (stick_in() != stick_was) {      /* a stick in or out: the list again */
            stick_was = !stick_was;
            scan();
            draw_list();
            status(stick_was ? "USB stick: its apps listed" : "USB stick out", C_GREEN);
        }
        if (msc.ejected != ejected) {       /* the computer let go: read the list again */
            ejected = msc.ejected;
            if (ejected && msc.writes != writes) {
                writes = msc.writes;
                scan();
                draw_list();
                status("list read again", C_GREEN);
            }
        }
        if (TSCL - t_scan < CYCLES_PER_MS) {
            controls_encoders();
            continue;
        }
        t_scan = TSCL;
        controls_scan();
        power_poll();
        wd_alive();
        while (controls_event(&e)) {
            static int reset_at = -1;
            if (note_shown && (e.type == EV_BTN_DOWN || e.type == EV_ENC))
                note_shown = 0, fill(0, LINE(14), W, 15, C_BLACK);       /* MINUS pressed on this line: OK resets its data */
            int d = 0;
            if (e.type == EV_BTN_DOWN && reset_at >= 0 && e.id != BTN_MINUS) {
                int was = reset_at;
                reset_at = -1;
                if (e.id == BTN_OK && (unsigned)was == sel) {
                    reset_data(apps[sel - BACK]);
                    continue;
                }
                status("not reset", C_GREY);
            }
            if (e.type == EV_BTN_DOWN && e.id == BTN_MINUS && sel >= BACK && sel < NITEMS) {
                const char *a = apps[sel - BACK], *p = !strncmp(a, "0:/", 3) ? a + 3 : a;
                char l[NAME_LEN], line[48];
                if (!strchr(p, '/')) {
                    status("not in a folder: no data of its own", C_GREY);
                    continue;
                }
                reset_at = (int)sel;
                strcpy(line, "reset ");
                strcat(line, app_label(a, l));
                strcat(line, "'s songs? OK");
                status(line, C_YELLOW);
                continue;
            }
            if (e.type == EV_ENC && e.id == ENC_TYPE)
                d = e.delta;
            else if (e.type == EV_BTN_DOWN && e.id == BTN_UP)
                d = -1;
            else if (e.type == EV_BTN_DOWN && e.id == BTN_DOWN)
                d = 1;
            else if (e.type == EV_BTN_DOWN && e.id == BTN_OK && NITEMS) {
                if (msc.mounted && !usbh_host_role) {
                    status("eject the USB disk first", C_RED);
                    continue;
                }
                if (BACK && sel == 0)
                    resume();
                else {
                    const char *name = apps[sel - BACK];
                    run(name);
                }
                draw_list();                /* it could not be started */
            }
            if (d && NITEMS) {
                sel = (sel + NITEMS + d) % NITEMS;
                draw_list();
            }
        }
        midi_flush();
    }
}
