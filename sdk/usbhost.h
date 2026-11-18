/* SPDX-License-Identifier: MIT */
/* The unit as a USB host on USB0: hubs, USB sticks (mass storage) and class-compliant MIDI
 * interfaces (a USB-to-DIN cable gives 5-pin MIDI), through TinyUSB (sdk/ext/tinyusb, MIT).
 * The stack is a library (work/glib/usbhost.a: set LIBS_<app> := usbhost in the Makefile);
 * this header is the polled glue, in the SDK's style. Include after lcd.h, then:
 *
 *   usbhost_init(mode)   power, PHY, the stack. USBH_OTG_ID: the ID pin decides host or
 *                        device, as at power-on; USBH_FORCE_HOST: host
 *                        whatever the cable says (the PHY is told VBUS is valid)
 *   usbhost_auto(on)     host or device by itself (below), from the mode it is in
 *   usbhost_poll()       at least once a millisecond: interrupts are not used
 *   usbh                 what is attached (for the app to show)
 *   usbh_msc_read/write  blocking 512-byte block I/O on the stick (ffdisk.h uses them)
 *   usbh_midi_read/send  MIDI from and to the interface, as bytes (DIN-style messages)
 *
 * VBUS: the unit powers its port in host mode (a stick came up through an unpowered hub);
 * how is not known (not GP4[15], which follows the headphone detect GP4[11]: the speaker).
 * Sonicware's manual (r27, 22.2) has a "MIDI HOST MODE" setting; power-on leaves CFGCHIP2's
 * OTG mode at 0; usbh_vbus() still overrides power_poll()'s handling of GP4[15].
 *
 * Long operations: the stack defers its waits (no busy delays), but usbh_msc_read/write
 * wait for the stick (a few ms per call, a second or more when it pauses) and poll meanwhile;
 * USBH_IDLE() runs while they wait: by default wd_kick() (watchdog.h, nothing else), so a
 * stick's pause is no hang to the watchdog or the soft restart. Define it to do more (keep
 * audio going), and kick in it too. (2026-11-18: with the
 * watchdog on, the launcher waited on a stick read past the 4 s guard and went back to the
 * loader, before the app it was loading could start.) */

#include "tusb.h"
#include "host/hcd.h"                      /* hcd_init: the host taken up again (dual role) */

#ifndef USBH_IDLE
#define USBH_IDLE()     wd_kick()
#endif

#define USBH_OTG_ID         0               /* CFGCHIP2 USB0OTGMODE values */
#define USBH_FORCE_HOST     1
#define USBH_CFGCHIP2       0x01C14184
#define USBH_PSC1           0x01E27000
#define USBH_DEVCTL         (*(volatile uint8_t *)0x01E00460)
#define USBH_MAXDEV         (CFG_TUH_DEVICE_MAX + CFG_TUH_HUB + 1)   /* hubs take the addresses after the devices */

static struct {
    unsigned clock_ok, mode, started, attaches, detaches, sessions;
    unsigned autom, auto_hosts;             /* usbhost_auto: on; times it turned host */
    uint16_t vid[USBH_MAXDEV], pid[USBH_MAXDEV];    /* by address; 0 when nothing there */
    uint8_t msc_addr;                       /* the stick's address, 0 if none */
    uint32_t msc_blocks, msc_block_size;
    unsigned msc_errors, msc_nosync, msc_ejected;   /* syncs refused; START STOP sent */
    uint8_t midi_idx;                       /* 0xFF if no MIDI interface */
    uint8_t midi_tx_cables, midi_rx_cables;
    unsigned midi_in, midi_out;             /* messages, for the app to show */
    uint32_t poll_max;                      /* the longest usbhost_poll, cycles (role changes too) */
    unsigned roles;                         /* changes of role */
} usbh = { .midi_idx = 0xFF };

/* TinyUSB's clock: milliseconds from the cycle counter (call at least every 11 s, which
 * usbhost_poll does) */
static uint32_t usbh_ms, usbh_t0;
uint32_t tusb_time_millis_api(void)
{
    uint32_t d = (TSCL - usbh_t0) / CYCLES_PER_MS;
    usbh_t0 += d * CYCLES_PER_MS;
    usbh_ms += d;
    return usbh_ms;
}

/* GP4[15]: -1 follows GP4[11] (power_poll), 0 off, 1 on */
static void usbh_vbus(int on)
{
    power_gp4_15 = on;
    power_poll();
}

static int usbhost_init(unsigned mode)
{
    unsigned t0;
    usbh.mode = mode;
    if ((REG32(USBH_PSC1 + 0x800 + 4 * 1) & 0x3F) != 3) {         /* USB0 is PSC1 module 1 */
        REG32(USBH_PSC1 + 0xA00 + 4 * 1) = (REG32(USBH_PSC1 + 0xA00 + 4 * 1) & ~0x1Fu) | 3;
        REG32(USBH_PSC1 + 0x120) = 1;
        while (REG32(USBH_PSC1 + 0x128) & 1)
            ;
    }
    REG32(0x01C14038) = 0x83E70B13;         /* KICK0R, KICK1R: unlock SYSCFG */
    REG32(0x01C1403C) = 0x95A4F1E0;
    REG32(USBH_CFGCHIP2) = 0x972 | 1u << 15;    /* StarterWare's value, PHY held in reset */
    delay_ms(1);
    REG32(USBH_CFGCHIP2) = (0x972 & ~(3u << 9)) | (mode & 3) << 13;
    t0 = TSCL;
    while (!(REG32(USBH_CFGCHIP2) & 1u << 17))  /* the PHY clock */
        if (TSCL - t0 > 100 * CYCLES_PER_MS)
            return 0;
    usbh.clock_ok = 1;
    REG32(0x01E00004) = 1;                  /* CTRLR: reset the controller */
    t0 = TSCL;
    while (REG32(0x01E00004) & 1)
        if (TSCL - t0 > 10 * CYCLES_PER_MS)
            break;
    REG32(0x01E00028) = 0xFFFFFFFF;         /* INTCLRR */
    usbh_t0 = TSCL;
    {
        tusb_rhport_init_t init = { TUSB_ROLE_HOST, TUSB_SPEED_AUTO };
        usbh.started = tusb_rhport_init(0, &init);
    }
    return usbh.started;
}

/* Before leaving the app (launch.h): end the session, reset the controller, GP4[15] back to
 * following GP4[11]. */
static void usbhost_stop(void)
{
    USBH_DEVCTL = 0;
    REG32(0x01E00004) = 1;                  /* CTRLR: reset */
    delay_ms(5);
    usbh.started = 0;
    power_gp4_15 = -1;
}

static void usbh_set_mode(unsigned m)
{
    uint32_t c = REG32(USBH_CFGCHIP2);
    REG32(USBH_CFGCHIP2) = (c & ~(3u << 13)) | m << 13;
}

/* Auto: no menu, no order to plug things in. The chip has no ID-change interrupt (Linux's
 * da8xx glue polls too) and on this unit the ID pin decided nothing (measured with a test app),
 * so VBUS decides. Listening as a device, a computer's 5 V reads valid (DEVCTL VBUS 3); an
 * OTG adapter's port only part way (91, "<VBusValid", on the unit): after half a second of
 * that, host. As a host with nothing attached for 1.1 s, listen again (a computer may have
 * been plugged in), and back to host if no computer's 5 V shows. A device plugged in while
 * listening is found within a second of the host's return. */
/* How long the host waits for a device before listening again: the OTG spec's TA_WAIT_BCON
 * (at least 1 s; Linux's musb: OTG_TIME_A_WAIT_BCON 1100). A device must show itself within
 * about 100 ms of VBUS, so this is ample; shorter also shortens the time a computer plugged in
 * during a host turn has 5 V from both sides (3 s at first). */
#ifndef USBH_WAIT_BCON
#define USBH_WAIT_BCON  1100
#endif

#ifdef APP_USB_DUAL
static void usbh_become_device(void);
#endif
/* Auto on or off. Off in a dual-role app: the device again, now, if the host has the port. */
static void usbhost_auto(int on)
{
    usbh.autom = on;
#ifdef APP_USB_DUAL
    if (!on && usbh_host_role)
        usbh_become_device();
#endif
}

#ifdef APP_USB_DUAL
/* Both roles in one app (app.h): the device of usbdev.h (MIDI, the disk, lab) while a computer
 * is on the port, TinyUSB's host otherwise. Each change resets the controller; the host only
 * gives way with nothing attached, so TinyUSB has nothing to forget. */

static void usbh_ctrl_reset(void)
{
    unsigned t0 = TSCL;
    USBH_DEVCTL = 0;
    REG32(0x01E00004) = 1;                  /* CTRLR */
    while (REG32(0x01E00004) & 1)
        if (TSCL - t0 > 10 * CYCLES_PER_MS)
            break;
    REG32(0x01E00028) = 0xFFFFFFFF;         /* INTCLRR */
}

/* Neither way resets the PHY: the device's usb_init did, and doing it again holds things up
 * for a millisecond and more (its delay, its clock), every change of role, which an app
 * making sound can't give (an audio app: a block is 1.33 ms). Only the controller is reset. */
static void usbh_become_host(void)
{
    tusb_rhport_init_t init = { TUSB_ROLE_HOST, TUSB_SPEED_AUTO };
    USB_W8(USB_POWER, 0);                   /* the device's pull-up off */
    usbh_ctrl_reset();
    usbh_set_mode(USBH_FORCE_HOST);
    if (!usbh.started) {                    /* the first time: TinyUSB itself */
        usbh.mode = USBH_FORCE_HOST, usbh.clock_ok = 1, usbh_t0 = TSCL;
        usbh.started = tusb_rhport_init(0, &init);
    } else
        hcd_init(0, &init);                 /* its session and interrupt enables, again */
    usbh_host_role = 1;
    usbh.roles++;
}

static void usbh_become_device(void)
{
    usbh_ctrl_reset();
    usbh_set_mode(USB_DEV_OTGMODE);
    usb_dev_start();                        /* usbdev.h: the controller as a device */
    usb.config = 0, usb.addr = 0;
    usbh_host_role = 0;
    usbh.roles++;
}
#define USBH_TO_HOST()   usbh_become_host()
#define USBH_TO_DEVICE() usbh_become_device()
#else
#define USBH_TO_HOST()   (USBH_DEVCTL = 0, usbh_set_mode(USBH_FORCE_HOST))
#define USBH_TO_DEVICE() (USBH_DEVCTL = 0, usbh_set_mode(USBH_OTG_ID))
#endif

static void usbh_auto_step(void)
{
    static uint32_t t_mode, t_valid, t_idle;
    unsigned mode = REG32(USBH_CFGCHIP2) >> 13 & 3, dc = USBH_DEVCTL;
    if (mode == USBH_OTG_ID) {
        if ((dc >> 3 & 3) == 3)             /* a computer's VBUS (or ours, still falling) */
            t_valid = TSCL;
        else if (TSCL - t_valid > 500 * CYCLES_PER_MS && TSCL - t_mode > 300 * CYCLES_PER_MS) {
            USBH_TO_HOST();
            t_mode = t_idle = TSCL;
            usbh.auto_hosts++;
        }
    } else if (mode == USBH_FORCE_HOST) {
        if (dc & 0x60)                      /* a device (or hub) attached */
            t_idle = TSCL;
        else if (TSCL - t_idle > USBH_WAIT_BCON * CYCLES_PER_MS) {
            USBH_TO_DEVICE();
            t_mode = t_valid = TSCL;
        }
    }
}

static void usbh_poll(void);
static void usbhost_poll(void)
{
    uint32_t t0 = TSCL, d;
    usbh_poll();
    d = TSCL - t0;
    if (d > usbh.poll_max)
        usbh.poll_max = d;
}

static void usbh_poll(void)
{
    static uint32_t t_sess, t_b;
    static int b_ending;                    /* a B session ended: ID now, host again from t_b + 2 ms */
#ifdef APP_USB_DUAL
    if (usbh.autom && !b_ending)
        usbh_auto_step();
    if (!usbh_host_role)                    /* the device's: its interrupts are usb_poll's */
        return;
#else
    if (!usbh.started)
        return;
    if (usbh.autom && !b_ending)
        usbh_auto_step();
#endif
    if (b_ending) {                         /* the second half of the B fix below, no wait in between */
        if (TSCL - t_b > 2 * CYCLES_PER_MS)
            usbh_set_mode(USBH_FORCE_HOST), b_ending = 0, t_sess = TSCL;
    } else
    /* The controller ends its session when its device goes, or when VBUS sags as one plugs in
     * (a stick's inrush), and then sees nothing more until a session is asked for again;
     * TinyUSB asks once, at start. So in forced host, ask again whenever it has ended (every
     * 100 ms at most): a device can be plugged in at any time (2026-11-02: before this it
     * took pressing OK, which also asked, several times). */
    if ((REG32(USBH_CFGCHIP2) >> 13 & 3) == USBH_FORCE_HOST && TSCL - t_sess > 100 * CYCLES_PER_MS) {
        unsigned dc = USBH_DEVCTL;
        /* The role is chosen as a session starts: one begun as a B device (in ID mode, VBUS
         * present) stays one when host is forced (DEVCTL 99 on the unit, 2026-11-02). End it;
         * the next one starts as the A device, the host (19, then 5D with a device). */
        /* (B with no session, 98, is how a reset controller reads: ask for one, below. Only
         * a session that has started as B is ended; treating 98 so too never asked: 2026-11-02) */
        if ((dc & 1) && (dc & 0x80)) {      /* a B session: end it, and force host anew */
            uint32_t c = REG32(USBH_CFGCHIP2);
            t_sess = TSCL;
            USBH_DEVCTL = dc & ~1u;
            /* Ending the session wasn't enough: after a hub was unplugged each new one came
             * up B again (98/99). The override seems to be taken when the mode changes, as
             * OK to ID and back did by hand: so ID, then host again. */
            (void)c;
            usbh_set_mode(USBH_OTG_ID);
            b_ending = 1, t_b = TSCL;       /* host again in 2 ms: not waited for here (audio) */
        } else if (!(dc & 1)) {
            t_sess = TSCL;
            USBH_DEVCTL = dc | 1u;
            usbh.sessions++;
        }
    }
    hcd_int_handler(0, false);
    tuh_task();
}

/* TinyUSB's callbacks */
void tuh_mount_cb(uint8_t daddr)
{
    if (daddr < USBH_MAXDEV)
        tuh_vid_pid_get(daddr, &usbh.vid[daddr], &usbh.pid[daddr]);
    usbh.attaches++;
}

void tuh_umount_cb(uint8_t daddr)
{
    if (daddr < USBH_MAXDEV)
        usbh.vid[daddr] = usbh.pid[daddr] = 0;
    usbh.detaches++;
}

void tuh_msc_mount_cb(uint8_t daddr)
{
    usbh.msc_addr = daddr;
    usbh.msc_ejected = 0;                   /* a stick (again): not ejected */
    usbh.msc_blocks = tuh_msc_get_block_count(daddr, 0);
    usbh.msc_block_size = tuh_msc_get_block_size(daddr, 0);
}

void tuh_msc_umount_cb(uint8_t daddr)
{
    if (daddr == usbh.msc_addr)
        usbh.msc_addr = 0;
}

void tuh_midi_mount_cb(uint8_t idx, const tuh_midi_mount_cb_t *m)
{
    usbh.midi_idx = idx;
    usbh.midi_rx_cables = m->rx_cable_count;
    usbh.midi_tx_cables = m->tx_cable_count;
}

void tuh_midi_umount_cb(uint8_t idx)
{
    if (idx == usbh.midi_idx)
        usbh.midi_idx = 0xFF;
}

/* Blocking block I/O on the stick (LUN 0, 512-byte blocks); 1 if it worked. */
static volatile int usbh_io_busy, usbh_io_ok;

static bool usbh_io_done(uint8_t daddr, const tuh_msc_complete_data_t *d)
{
    (void)daddr;
    usbh_io_ok = d->csw->status == 0;
    usbh_io_busy = 0;
    return true;
}

/* The MUSB driver's notes (sdk/ext/README.md, patch 4): the last RXCSRL it saw, the bulk IN
 * endpoint's bInterval as the device gave it, NAK timeouts retried. A wait that gives up keeps
 * them (usbh_fail_*) for the app to show. */
extern volatile unsigned musb_elz_rx_csrl, musb_elz_rx_interval, musb_elz_nakto, musb_elz_rxerr;
static unsigned usbh_fail_csrl, usbh_fail_iv, usbh_fail_n;

/* The wait for one command (the stick's answer, at most 5 s): 1 if it went well */
static int usbh_msc_wait(uint8_t a, bool ok)
{
    unsigned t0 = TSCL;
    if (!ok) {
        usbh_io_busy = 0;
        usbh.msc_errors++;
        return 0;
    }
    while (usbh_io_busy && tuh_msc_mounted(a)) {
        usbhost_poll();
        USBH_IDLE();
        if (TSCL - t0 > 5000u * CYCLES_PER_MS) {
            usbh_fail_csrl = musb_elz_rx_csrl | 0x10000u, usbh_fail_iv = musb_elz_rx_interval;
            usbh_fail_n++;
            break;                          /* the stick went quiet: give up (5 s) */
        }
    }
    if (usbh_io_busy || !usbh_io_ok)
        usbh.msc_errors++;
    return !usbh_io_busy && usbh_io_ok;
}

/* A command that failed outright (the data or the status went wrong: msc_host.c, patch 5) is
 * sent again, twice at most; one that timed out isn't, as the stick's side is then lost. */
static unsigned usbh_msc_retries;
static int usbh_msc_io(int write, void *buf, uint32_t lba, unsigned count)
{
    uint8_t a = usbh.msc_addr;
    unsigned tries;
    for (tries = 0; tries < 3; tries++) {
        if (!a || !tuh_msc_mounted(a))
            return 0;
        if (tries)
            usbh_msc_retries++;
        usbh_io_busy = 1;
        usbh_io_ok = 0;
        if (usbh_msc_wait(a, write ? tuh_msc_write10(a, 0, buf, lba, count, usbh_io_done, 0)
                                   : tuh_msc_read10(a, 0, buf, lba, count, usbh_io_done, 0)))
            return 1;
        if (usbh_io_busy)                   /* timed out */
            return 0;
    }
    return 0;
}

/* A SCSI command with no data (cdb: 6 or 10 bytes) */
static int usbh_msc_cmd(const uint8_t *cdb, unsigned len)
{
    uint8_t a = usbh.msc_addr;
    msc_cbw_t cbw;
    if (!a || !tuh_msc_mounted(a))
        return 0;
    memset(&cbw, 0, sizeof cbw);
    cbw.signature = MSC_CBW_SIGNATURE;
    cbw.tag = 0x454C5A31;                   /* "ELZ1" */
    cbw.cmd_len = (uint8_t)len;
    memcpy(cbw.command, cdb, len);
    usbh_io_busy = 1;
    usbh_io_ok = 0;
    return usbh_msc_wait(a, tuh_msc_scsi_command(a, &cbw, 0, usbh_io_done, 0));
}

/* The stick's own write cache to its flash (SYNCHRONIZE CACHE (10)), as a computer does: a
 * stick pulled a few seconds after a write had kept none of it (2026-11-02). FatFs asks at
 * every f_sync / f_close (ffdisk.h, CTRL_SYNC). A stick without the command has no cache
 * to speak of: a refusal counts as done (usbh.msc_nosync). */
static int usbh_msc_sync(void)
{
    static const uint8_t sync10[10] = { 0x35 };
    if (!usbh_msc_cmd(sync10, sizeof sync10)) {
        if (!usbh.msc_addr)
            return 0;
        usbh.msc_errors--, usbh.msc_nosync++;
    }
    return 1;
}

/* Before pulling the stick: its cache flushed, then START STOP UNIT (stop, eject). The app
 * unmounts its file system first (f_unmount). */
static int usbh_msc_eject(void)
{
    static const uint8_t stop[6] = { 0x1B, 0, 0, 0, 0x02 };    /* LoEj 1, Start 0 */
    int ok = usbh_msc_sync();
    if (ok && usbh_msc_cmd(stop, sizeof stop))
        usbh.msc_ejected = 1;
    return ok;
}

static int usbh_msc_read(void *buf, uint32_t lba, unsigned count)        { return usbh_msc_io(0, buf, lba, count); }
static int usbh_msc_write(const void *buf, uint32_t lba, unsigned count) { return usbh_msc_io(1, (void *)buf, lba, count); }

/* MIDI from the interface: one message (status and data bytes, as on a DIN cable) into m
 * (3 bytes; SysEx arrives in pieces); returns its length, 0 if none. */
static unsigned usbh_midi_read(uint8_t *m)
{
    uint8_t p[4];
    if (usbh.midi_idx == 0xFF)
        return 0;
    while (tuh_midi_packet_read_n(usbh.midi_idx, p, 4) == 4) {
        static const uint8_t len[16] = { 0, 0, 2, 3, 3, 1, 2, 3, 3, 3, 3, 3, 2, 2, 3, 1 };
        unsigned n = len[p[0] & 15];
        if (!n)
            continue;
        m[0] = p[1]; m[1] = p[2]; m[2] = p[3];
        usbh.midi_in++;
        return n;
    }
    return 0;
}

/* MIDI to the interface (cable 0); call usbh_midi_flush() once per loop. */
static void usbh_midi_send(uint8_t status, uint8_t d1, uint8_t d2)
{
    uint8_t m[3] = { status, d1, d2 };
    unsigned n = (status & 0xE0) == 0xC0 ? 2 : status >= 0xF0 ? 1 : 3;
    if (usbh.midi_idx == 0xFF || !usbh.midi_tx_cables)
        return;
    tuh_midi_stream_write(usbh.midi_idx, 0, m, n);
    usbh.midi_out++;
}

static void usbh_midi_flush(void)
{
    if (usbh.midi_idx != 0xFF)
        tuh_midi_write_flush(usbh.midi_idx);
}
