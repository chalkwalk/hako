/* SPDX-License-Identifier: MIT */
/* Restart into a new APP.BIN without the boot menu or a power cycle: copy APP.BIN to the
 * USB disk from the computer (usbmsc.h), eject it, and the unit runs the new app. With the
 * launcher (launcher/, as APP.BIN), the same for the app's own file (SYNTH.APP, say,
 * named in the mailbox, launch.h), and three quick clicks of the power button go back to
 * the launcher's menu.
 *
 *   reload_init()      at start-up, after fat_mount(): remembers the app file's header
 *   reload_poll()      each loop: after an eject that followed writes, reads that header
 *                      again; if it changed (the image CRC is in it), app_reload(). After
 *                      three clicks (power_menu_request, lcd.h), the menu
 *   app_reload()       stops the audio DMA and USB and starts the flashed loader again,
 *                      which loads APP.BIN as at power-on
 *
 * It also answers `hako` (sdk/appsysex.h) over USB MIDI, through usbmidi.h's
 * midi_sysex_hook, while the app reads its MIDI as usual: PING with "app NAME", and MENU
 * (go to the launcher's menu, where the app is then sent) with an ACK, then app_reload().
 * DISK (08), with no byte: who has the USB disk; with 0: give it to the computer, 1: to the
 * unit (usbmsc.h msc_take/msc_give). The answer is 41 "disk computer" or "disk unit", or
 * 7F "eject the disk first" when the computer may still have it.
 *
 * The loader's entry is read from the flash (SYSTEM at 0x100000, the mmtd header's entry
 * field, as the bootloader uses it); nothing happens unless it is in the loader's area
 * (the loader at 0xC141B480, below the apps at 0xC1800000), so with a firmware
 * other than the loader on the unit app_reload() just returns. Include after usbmsc.h
 * and audio_hw.h. */

#include "launch.h"
#include "rescue.h"                         /* the soft restart, armed under the watchdog */
#ifdef APP_RESUME
#include "resume.h"                         /* back to the app as it was, after the menu */
#endif
#ifdef LAB
#include "lab.h"                            /* the lab commands (0x10 and up) */
#endif

#ifdef RELOAD_RAM_BASE
/* 09 RAM seq(2) enc(up to 512 bytes): into memory at RELOAD_RAM_BASE + seq * 512, decoded as it
 * comes, as a message is far longer than reload_sx. */
static uint8_t *reload_ram_p, *reload_ram_end;
static unsigned reload_ram_i, reload_ram_hi;
/* an app may take a RAM message for itself (samples sent over lab): the place for seq's 512
 * bytes, or 0 for RELOAD_RAM_BASE's. Called as the message begins. */
static uint8_t *(*reload_ram_hook)(unsigned seq);
#endif

static uint8_t reload_hdr[32];              /* the app file's header at start-up */
static char reload_name[16];                /* the app's file: APP.BIN, or as the launcher says */
static char reload_file[LAUNCH_HOME_LEN];   /* where it is on the disk: reload_name, or in its folder ("SYNTH/SYNTH.APP") */
static unsigned reload_writes, reload_ejected;
static uint8_t reload_sx[24];                /* a SysEx for us, F0 and F7 not included */
static unsigned reload_sx_len, reload_sx_in, reload_sx_menu;
/* an app that keeps who has the disk (a setting) does DISK itself: 1 done (or to be done
 * soon, from its loop: this runs inside the USB MIDI handling, no place for file writes),
 * 0 refused */
static int (*reload_disk_hook)(int unit);
static void (*reload_leave_hook)(void);     /* before leaving for the launcher */

static void reload_sysex_reply(uint8_t cmd, const char *text)
{
    uint8_t r[32] = { 0xF0, 0x7D, 0x45, 0x4C, 0x5A };
    unsigned n = 5;
    r[n++] = cmd;
    if (!text) {                            /* ACK seq 0 */
        r[n++] = 0;
        r[n++] = 0;
    }
    while (text && *text && n < sizeof r - 1)
        r[n++] = *text++ & 0x7F;
    r[n++] = 0xF7;
    midi_send_sysex(r, n);
}

static void reload_sysex(const uint8_t *p, unsigned n)
{
    while (n--) {
        uint8_t b = *p++;
        if (b == 0xF0) {
            reload_sx_in = 1;
            reload_sx_len = 0;
#ifdef RELOAD_RAM_BASE
            midi_sysex_bulk = 0;
#endif
        } else if (!reload_sx_in || b >= 0xF8) {
            continue;
        } else if (b == 0xF7) {
            reload_sx_in = 0;
            if (reload_sx_len < 5 || memcmp(reload_sx, "\x7D\x45\x4C\x5A", 4))
                continue;
#ifdef LAB
            if (reload_sx[4] >= 0x10) {
                lab_command(reload_sx + 4, reload_sx_len - 4);
                continue;
            }
#endif
#ifdef RELOAD_RAM_BASE
            if (reload_sx[4] == 9 && reload_sx_len == 7) {
                uint8_t r[] = { 0xF0, 0x7D, 0x45, 0x4C, 0x5A, 0x40, reload_sx[5], reload_sx[6], 0xF7 };
                midi_send_sysex(r, sizeof r);
                midi_sysex_bulk = 0;
                continue;
            }
#endif
            if (reload_sx[4] == 8 && reload_sx_len <= 6) {  /* DISK [0 computer, 1 unit] */
                if (reload_sx_len == 6 && !(reload_disk_hook ? reload_disk_hook(reload_sx[5] != 0)
                                            : reload_sx[5] ? msc_take() : msc_give()))
                    reload_sysex_reply(0x7F, reload_sx[5] ? "eject the disk first" : "disk: flash write failed");
                else                        /* (an app's hook may finish it a moment later) */
                    reload_sysex_reply(0x41, (reload_sx_len == 6 ? reload_sx[5] : msc.unit) ? "disk unit" : "disk computer");
                continue;
            }
            if (reload_sx_len != 5)
                continue;
            if (reload_sx[4] == 1) {        /* PING */
                char t[24] = "app ";
                strcat(t, reload_name);
                reload_sysex_reply(0x41, t);
            } else if (reload_sx[4] == 5) { /* MENU: to the launcher, after the ACK is out */
                reload_sysex_reply(0x40, 0);
                reload_sx_menu = 1;
            }
        } else if (b & 0x80) {
            reload_sx_in = 0;
#ifdef RELOAD_RAM_BASE
            midi_sysex_bulk = 0;
#endif
#ifdef RELOAD_RAM_BASE
        } else if (reload_sx_len == 7 && reload_sx[4] == 9) {
            if (!reload_ram_i)
                reload_ram_hi = b;
            else if (reload_ram_p < reload_ram_end)
                *reload_ram_p++ = b | (reload_ram_hi >> (reload_ram_i - 1) & 1) << 7;
            reload_ram_i = (reload_ram_i + 1) & 7;
#endif
        } else if (reload_sx_len < sizeof reload_sx) {
            reload_sx[reload_sx_len++] = b;
#ifdef RELOAD_RAM_BASE
            if (reload_sx_len == 7 && reload_sx[4] == 9) {
                unsigned seq = reload_sx[5] | reload_sx[6] << 7;
                uint8_t *d = reload_ram_hook ? reload_ram_hook(seq) : 0;
                reload_ram_p = d ? d : (uint8_t *)RELOAD_RAM_BASE + seq * 512u;
                reload_ram_end = d ? d + 512 : (uint8_t *)RELOAD_RAM_BASE + RELOAD_RAM_SIZE;
                reload_ram_i = 0;
                midi_sysex_bulk = 1;
            }
#endif
        }
    }
}

static int reload_header(uint8_t *h)
{
    static uint8_t b[512];
    struct fat_file f;
    if (!fat_open(reload_file, &f) || fat_read(&f, b, 512) < 32)
        return 0;
    memcpy(h, b, 32);
    return 1;
}

static void reload_init(void)
{
    launch_running(reload_name);
    if (!launch_home_file(reload_file, sizeof reload_file) || strncmp(reload_file, "1:/", 3))
        strcpy(reload_file, reload_name);   /* (an app on a stick: the computer can't write it) */
    else
        memmove(reload_file, reload_file + 3, sizeof reload_file - 3);
    reload_header(reload_hdr);
    reload_writes = msc.writes;
    midi_sysex_hook = reload_sysex;
}

/* The host side of the port, if the app has one (app.h sets it: usbhost.h comes after this) */
static void (*reload_host_stop)(void);

static void app_reload(void)
{
    if (!launch_loader_entry())
        return;
    rescue_off();                           /* the next app overwrites the vectors */
    /* A host session (a stick) ended and the controller reset, as the launcher does before it
     * starts an app: the launcher had found it still running (2026-11-18, stick loads went
     * wrong once a USB-host app had run) */
    if (reload_host_stop)
        reload_host_stop();
    audio_silence();
    audio_dma_forget();                     /* no more DMA into the memory being loaded (audio_hw.h) */
    REG32(GBLCTL) = 0;                      /* McASP0 stopped, as before audio_start */
    usb_disconnect();                       /* the computer sees the unit go */
    delay_ms(20);
    launch_to_loader();
}

/* Call each loop: reloads after the computer has written and ejected the disk, if APP.BIN
 * is a different file now. Returns only if it is not. */
static void reload_poll(void)
{
    uint8_t h[32];
    if (!rescue.armed && wd_running())      /* an app the launcher sent: the soft restart too */
        rescue_arm(RESCUE_LIVE);
#ifdef LAB
    lab_poll();
#endif
    if (reload_sx_menu) {                   /* hako asked: the ACK out first */
        uint32_t t0 = TSCL;
        while (midi_tx_len && TSCL - t0 < 50 * CYCLES_PER_MS) {
            usb_poll();
            midi_flush();
        }
        reload_sx_menu = 0;
        power_menu_request = 1;
    }
    if (power_menu_request) {               /* three clicks: back to the launcher's menu */
        power_menu_request = 0;
        if (reload_leave_hook)              /* the app's last word */
            reload_leave_hook();
#ifdef APP_RESUME
        if (setjmp(resume_ctx)) {           /* back from the menu (resume.h): carry on */
            if (resume_back_hook)
                resume_back_hook();
            return;
        }
        launch_resume_note((uint32_t)resume_entry, reload_name);
#endif
        launch_request(LAUNCH_MENU, 0);
        app_reload();
    }
    if (msc.ejected == reload_ejected)
        return;
    reload_ejected = msc.ejected;
    if (!msc.ejected || msc.writes == reload_writes)
        return;
    reload_writes = msc.writes;
    fat_invalidate();
    if (fat_mount() == 0 && reload_header(h) && memcmp(h, reload_hdr, 32)) {
        launch_request(LAUNCH_RUN, reload_name);
        app_reload();
    }
}
