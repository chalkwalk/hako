/* SPDX-License-Identifier: MIT */
/* The common foundation of an app: what every app needs to stay reachable, so that one
 * that goes wrong can still be switched off, sent back to the launcher, or replaced over
 * USB without a hand on the unit.
 *
 *   app_begin()      the board, the screen (black, backlight on), the controls, the flash
 *                    and its disk (FAT mounted), the launcher's hooks (reload.h), and the
 *                    timer interrupt (rescue.h). USB starts at the first app_service().
 *   app_service()    once a time round the main loop (an audio block, say): USB (MIDI the
 *                    app didn't read since the last call is read and dropped: SysEx is
 *                    parsed there, the launcher's and lab mode's), the disk
 *                    for the computer, the power button (held 1 s: off; three clicks: the
 *                    launcher), the watchdog, `hako`'s PING and MENU (to the
 *                    launcher, where the next app is sent), and lab mode (`hako screen`, `hako press`)
 *   app_poll()       the same, for a wait during the start-up (a USB stick coming up, say):
 *                    it doesn't end the start-up as app_service() does (below)
 *   app_progress()   during the start-up, after each piece of a slow job that is moving (a
 *                    file read, 32 KB of one): the start-up's 28 s start again (below)
 *   app_forever()    nothing left to do (a test that has finished): app_service() for ever
 *   app_halt(msg)    a dead end (a start-up step failed, ...): the message in red at the
 *                    bottom, the audio silenced, and app_forever()
 *
 * And from the interrupt (Timer64P0, every 100 ms, whatever the main loop is doing):
 *   - the power button held 2 s: off, even if the app is stuck
 *   - the start-up (app_begin() to the first app_service()) longer than 28 s, or, once the
 *     main loop has started, no app_service() (no watchdog kick) for 4 s, or none for 28 s
 *     while something kicks: the soft restart, back to the launcher's menu ("(RESCUE)"), the
 *     power kept on. Long jobs in the main loop call power_poll() (flash writes do) or
 *     app_service().
 *   So: the first app_service() says the start-up is over. Everything slow goes before it
 *   (files: the internal disk about 1 MB/s; a USB stick is quick when it reads, but a read can stall),
 *   within 28 s, or with app_progress() after each piece; a wait during the start-up calls
 *   app_poll(), never app_service() (2026-11-18: an app started from a stick waited for it
 *   with app_service(), then read 3.4 MB under the 4 s check, and went back to the menu;
 *   then a stalled stick read passed the 28 s).
 *
 * The app includes this in place of lcd.h ... reload.h, and its own headers after it.
 * Before it, it may define CON_Y0 (text.h), AUDIO_IDLE and MSC_STALL (what runs while
 * waiting for audio, and while the computer makes the disk wait; by default USB and the
 * encoders, and silence), APP_MSC_US (the disk's share of a time round, 300 us) and
 * APP_NO_LAB (or APP_NO_LAB_VIDEO). An app that is a USB host (usbhost.h) instead defines APP_USB_HOST: then
 * there is no USB device (no MIDI, disk or lab: the port is the host's), and app_service()
 * keeps the power button, the three clicks and the soft restart. APP_USB_DUAL is both: the
 * device while a computer is on the port, the host otherwise (usbhost.h, usbhost_auto). */

#ifndef APP_H
#define APP_H

#if !defined(APP_NO_LAB) && !defined(APP_USB_HOST)
#define LAB                                 /* sdk/lab.h: driven and watched over USB MIDI */
#if !defined(APP_NO_LAB_VIDEO) && !defined(LAB_VIDEO)
#define LAB_VIDEO                           /* `hako screen video`, `hako film`: idle until asked */
#endif
#endif
#ifndef APP_MSC_US
#define APP_MSC_US      300
#endif

#include "lcd.h"                            /* board_init, the LCD, fill, power_poll, the watchdog */
#include "text.h"                           /* text, con_print / con_update */
#include "controls.h"                       /* keys, buttons, encoders, LEDs as events */

#ifdef APP_USB_HOST

#include "audio_hw.h"                       /* (rescue.h stops the audio DMA) */
#include "spiflash.h"
#include "spiflash_wr.h"
#include "usbhost.h"
#define usb_disconnect() usbhost_stop()     /* rescue.h's, as for a device */
#include "launch.h"
#include "rescue.h"

#else

static unsigned app_usb_on;                 /* usb_init() done: at the first app_service() */
#ifdef APP_USB_DUAL
#ifndef USB_DEV_OTGMODE
#define USB_DEV_OTGMODE 0u                  /* the device in ID mode: VBUS as it is (usbdev.h) */
#endif
static unsigned usbh_host_role;             /* 1: the port is the host's (usbhost.h): no usb_poll */
#define APP_DEVICE_ON() (app_usb_on && !usbh_host_role)
#else
#define APP_DEVICE_ON() app_usb_on
#endif
static unsigned app_midi_seen;              /* midi_reads at the last app_service() */
#define USB_MSC                             /* MIDI and the USB disk */
#include "usbmidi.h"                        /* USB MIDI device (includes usbdev.h) */
static void (*app_idle_hook)(void);        /* the app's own work while waiting for a block (fb.h's fb_idle) */
#ifndef AUDIO_IDLE
#ifndef LAB_IDLE
#define LAB_IDLE() ((void)0)
#endif
#define AUDIO_IDLE() (lcd_dma_busy(), app_idle_hook ? app_idle_hook() : (void)0, controls_encoders(), APP_DEVICE_ON() ? (usb_poll(), midi_bulk_idle(), LAB_IDLE()) : (void)0)
#endif
#include "audio_hw.h"                       /* codec, McASP0, EDMA blocks of 64 frames */
#include "spiflash.h"                       /* SPI flash, read only */
#include "fat.h"                            /* FAT16 on the USB disk, read */
#include "spiflash_wr.h"                    /* flash writes, only inside the USB disk */
#include "fatw.h"                           /* FAT16 file writes */
#ifndef MSC_STALL
#define MSC_STALL() audio_silence()         /* a flash erase for the computer: silence */
#endif
#include "usbmsc.h"                         /* the USB disk, for the computer */
#include "reload.h"                         /* the launcher: three clicks, `hako run`, the soft restart */

static const char *app_fat;                 /* fat_mount()'s answer: 0, or what is wrong with the disk */

#ifdef APP_USB_DUAL                         /* (launch.h: reload.h has it) */
#include "usbhost.h"                        /* after usbdev.h: the roles use its usb_init */
/* Leaving for the launcher (reload.h): the host's session ended, if it is running */
static void app_host_stop(void)
{
    if (usbh_host_role)
        usbhost_stop(), usbh_host_role = 0;
}
#define APP_HOST_STOP_SET() (reload_host_stop = app_host_stop)
#else
#define APP_HOST_STOP_SET() ((void)0)
#endif

#endif

#ifdef APP_RESUME
static void app_back(void);
#endif
static void app_begin(void)
{
    board_init();
    lcd_init();
    fill(0, 0, W, H, C_BLACK);
    backlight_on(127);
    controls_init();
    spiflash_init();
#ifndef APP_USB_HOST
    app_fat = fat_mount();
    reload_init();
    APP_HOST_STOP_SET();
#endif
    rescue_arm(RESCUE_LIVE);                /* the power button now; the hang check from app_service */
    rescue.watch = 0;
    launch_resume_clear();                  /* a fresh start: whatever was left to go back to is gone */
#ifdef APP_RESUME
    resume_back_hook = app_back;
#endif
}

#ifdef APP_RESUME
/* Back from the launcher's menu (resume.h): what app_begin set up, again, as the launcher used
 * it all; then the app's own part. USB starts again at the next app_service. */
static void app_back(void)
{
    rescue.armed = 0;                       /* (off: app_reload disarmed it, whatever memory says) */
    board_init();
    lcd_dma_on = 0;                         /* (a transfer left running: the controller is set up anew) */
    lcd_init();
    fill(0, 0, W, H, C_BLACK);
    backlight_on(127);
    controls_init();
    spiflash_init();
    fat_invalidate();                       /* the computer may have written the disk meanwhile */
    app_fat = fat_mount();
    reload_init();
    rescue_arm(RESCUE_LIVE);
    rescue.watch = 0;
    app_usb_on = 0;
    if (resume_hook)
        resume_hook();
}
#endif

static void app_poll(void)
{
#ifdef APP_USB_HOST
    power_poll();
    wd_alive();
    if (power_menu_request) {               /* three clicks: the launcher's menu */
        power_menu_request = 0;
        rescue_off();
        usbhost_stop();
        delay_ms(20);
        launch_request(LAUNCH_MENU, 0);
        launch_to_loader();
    }
#else
    if (!app_usb_on) {
        usb_init();
        app_usb_on = 1;
    }
#ifdef APP_USB_DUAL
    usbhost_poll();                         /* the host's work, and auto's changes of role */
    if (usbh_host_role) {
        midi_flush();                       /* what the app sent, to the device on the port */
        power_poll();
        wd_alive();
        if (power_menu_request) {           /* three clicks: as APP_USB_HOST */
            power_menu_request = 0;
            rescue_off();
            usbhost_stop();
            delay_ms(20);
            launch_request(LAUNCH_MENU, 0);
            launch_to_loader();
        }
        return;
    }
#endif
    usb_poll();
    if (midi_reads == app_midi_seen) {      /* the app reads no MIDI: SysEx is seen in midi_read */
        uint8_t m[3];
        while (midi_read(m))
            ;
    }
    app_midi_seen = midi_reads;
    power_poll();
    wd_alive();
    midi_flush();
    msc_poll(APP_MSC_US);
    reload_poll();
#endif
}

/* During the start-up, a slow job that is still moving (a file coming over USB): the start-up's
 * 28 s counted again from now. Call it after each piece (a file, a 32 KB read); a piece that
 * itself takes 28 s is still a hang. Also power_poll (the power button, the watchdog's kick). */
static void app_progress(void)
{
    if (!rescue.watch)
        rescue.starting = 0;
    power_poll();
}

/* The main loop's: app_poll, and the hang check on from now (4 s without one: the menu) */
static void app_service(void)
{
    app_poll();
    rescue.watch = 1;
}

static void app_forever(void)
{
    for (;;) {
        app_service();
        con_update(CON_COLS);
    }
}

static void app_halt(const char *msg)
{
    audio_silence();
    con_print(CON_ROWS - 1, 0, msg, C_RED);
    app_forever();
}

#endif
