/* SPDX-License-Identifier: MIT */
/* Host test of the USB device code (sdk/usbdev.h, sdk/usbmidi.h), compiled unchanged against
 * an emulated MUSB core, with this file playing the host: a Linux-style enumeration, the
 * requests that must be stalled, then MIDI both ways over EP1. Checks the descriptors' own
 * consistency too (lengths, wTotalLength, the MIDI streaming header's total).
 *
 * With -DUSB_MSC it is also the USB disk's host (sdk/usbmsc.h, on an emulated SPI NOR
 * flash, emu_flash.h): it writes the disk to match a new image through SCSI WRITE (10),
 * reads the whole disk back, and checks the guard, sense data, padding and eject.
 *
 *   gcc -Isdk -o usb_test tests/host/usb_test.c && ./usb_test      (tests/host/run.sh)
 *   usb_test FLASH.img NEWDISK.img OUT.img                         (built with -DUSB_MSC) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); exit(1); } } while (0)

/* --- the emulated core --- */
#define CSR0_RXPKTRDY_  0x01
#define CSR0_TXPKTRDY_  0x02
#define CSR0_SENTSTALL_ 0x04
#define CSR0_DATAEND_   0x08
#define CSR0_SETUPEND_  0x10

static struct {
    uint8_t index, faddr, power, intrusb;
    uint16_t csr0;                          /* EP0 status bits */
    uint8_t rx0[64]; unsigned rx0_n, rx0_pos;
    uint8_t tx0[64]; unsigned tx0_n;
    struct {                                /* bulk endpoints 1 and 2 */
        uint16_t rxcsr, txcsr;
        uint8_t rx[64]; unsigned rx_n, rx_pos;
        uint8_t tx[64]; unsigned tx_n;
        uint8_t txfifosz, rxfifosz;
        uint16_t txfifoaddr, rxfifoaddr;
    } ep[3];
} c;
#define rxcsr1 ep[1].rxcsr
#define txcsr1 ep[1].txcsr
#define rx1 ep[1].rx
#define rx1_n ep[1].rx_n
#define rx1_pos ep[1].rx_pos
#define tx1 ep[1].tx
#define tx1_n ep[1].tx_n

/* what the host saw in the current control transfer */
static uint8_t in_data[1024];
static unsigned in_n, packets, last_packet, stalled, done, addr_at_status;

static unsigned emu_r(uint32_t a)
{
    switch (a - 0x01E00000) {
    case 0x400: return c.faddr;
    case 0x401: return c.power;
    case 0x40A: { unsigned v = c.intrusb; c.intrusb = 0; return v; }   /* read clears */
    case 0x40E: return c.index;
    case 0x412: return c.index == 0 ? c.csr0 : c.ep[c.index].txcsr;
    case 0x416: return c.index ? c.ep[c.index].rxcsr : 0;
    case 0x418: return c.index == 0 ? c.rx0_n - c.rx0_pos : c.ep[c.index].rx_n - c.ep[c.index].rx_pos;
    case 0x420: return c.rx0_pos < c.rx0_n ? c.rx0[c.rx0_pos++] : 0;
    case 0x424: return c.rx1_pos < c.rx1_n ? c.rx1[c.rx1_pos++] : 0;
    case 0x428: return c.ep[2].rx_pos < c.ep[2].rx_n ? c.ep[2].rx[c.ep[2].rx_pos++] : 0;
    case 0x020: return 0;                   /* wrapper INTSRCR: the core register suffices */
    case 0x004: return 0;                   /* CTRLR: reset done */
    }
    return 0;
}

static void emu_w(uint32_t a, unsigned v)
{
    switch (a - 0x01E00000) {
    case 0x400: c.faddr = v; break;
    case 0x401: c.power = v; break;
    case 0x40E: c.index = v; break;
    case 0x420: CHECK(c.tx0_n < 64, "EP0 FIFO overflow"); c.tx0[c.tx0_n++] = v; break;
    case 0x424: case 0x428: {
        unsigned e = (a - 0x01E00420) / 4;
        CHECK(c.ep[e].tx_n < 64, "EP%u FIFO overflow", e);
        CHECK(!(c.ep[e].txcsr & 1), "EP%u FIFO written while a packet waits", e);
        c.ep[e].tx[c.ep[e].tx_n++] = v;
        break;
    }
    case 0x463: if (c.index) c.ep[c.index].rxfifosz = v; break;
    case 0x462: if (c.index) c.ep[c.index].txfifosz = v; break;
    case 0x464: if (c.index) c.ep[c.index].txfifoaddr = v; break;
    case 0x466: if (c.index) c.ep[c.index].rxfifoaddr = v; break;
    case 0x416:
        if (c.index && !(v & 1))
            c.ep[c.index].rxcsr &= ~1;      /* RXPKTRDY cleared: FIFO free */
        if (c.index && v & 0x10)
            c.ep[c.index].rx_n = c.ep[c.index].rx_pos = 0;     /* flush */
        break;
    case 0x412:
        if (c.index) {                      /* TXCSR */
            if (v & 0x08)
                c.ep[c.index].tx_n = 0;     /* flush */
            if (v & 1)
                c.ep[c.index].txcsr |= 1;   /* the host takes it */
            break;
        }
        if (v & 0x80)
            c.csr0 &= ~CSR0_SETUPEND_;
        if (v & 0x40)
            c.csr0 &= ~CSR0_RXPKTRDY_;      /* serviced: the setup packet is consumed */
        if (!(v & CSR0_SENTSTALL_))
            c.csr0 &= ~CSR0_SENTSTALL_;
        if (v & 0x20) {                     /* SENDSTALL: the host sees a STALL */
            stalled = 1;
            done = 1;
            c.csr0 |= CSR0_SENTSTALL_;
        }
        if (v & CSR0_TXPKTRDY_) {           /* an IN packet: the host takes it at once */
            CHECK(in_n + c.tx0_n <= sizeof in_data, "too much IN data");
            memcpy(in_data + in_n, c.tx0, c.tx0_n);
            in_n += c.tx0_n;
            last_packet = c.tx0_n;
            packets++;
            c.tx0_n = 0;
        }
        if (v & CSR0_DATAEND_) {            /* the last packet, or no data stage: status */
            addr_at_status = c.faddr;
            done = 1;
        }
        break;
    case 0x028: break;                      /* INTCLRR */
    }
}

#define USB_R8(a)       emu_r(a)
#define USB_R16(a)      emu_r(a)
#define USB_R32(a)      emu_r(a)
#define USB_W8(a, v)    emu_w(a, v)
#define USB_W16(a, v)   emu_w(a, v)
#define USB_W32(a, v)   emu_w(a, v)

#ifdef USB_MSC
#include "emu_flash.h"
#endif

/* PSC, KICK, CFGCHIP2: read back "enabled", and the PHY clock as good */
static uint32_t other;
static volatile uint32_t *emu_reg32(uint32_t a)
{
#ifdef USB_MSC
    volatile uint32_t *r = emu_spi_reg(a);
    if (r)
        return r;
#endif
    other = a == 0x01C14184 ? 1u << 17 : 3;
    return &other;
}
#define REG32(a)        (*emu_reg32(a))
static uint32_t tscl;
#define TSCL            (tscl += 1000)
#define CYCLES_PER_MS   1000000u
static void delay_ms(unsigned ms) { (void)ms; }

#include "usbmidi.h"
#ifdef USB_MSC
#include "spiflash.h"
#include "spiflash_wr.h"
#include "usbmsc.h"
#define CONFIG_LEN 124
#define N_IFACES 3
#define N_EPS 4
#else
#define CONFIG_LEN 101
#define N_IFACES 2
#define N_EPS 2
#endif

/* --- the host --- */
static void bus_reset(void)
{
    c.intrusb |= 4;
    c.faddr = 0;
    usb_poll();
}

/* One control transfer: returns the IN data length, or -1 for a STALL */
static int control(uint8_t type, uint8_t req, unsigned value, unsigned index, unsigned length)
{
    uint8_t s[8] = { type, req, value, value >> 8, index, index >> 8, length, length >> 8 };
    unsigned polls;
    memcpy(c.rx0, s, 8);
    c.rx0_n = 8;
    c.rx0_pos = 0;
    c.csr0 |= CSR0_RXPKTRDY_;
    in_n = packets = last_packet = stalled = done = 0;
    for (polls = 0; polls < 10 && !done; polls++)
        usb_poll();
    CHECK(done, "request %02x %02x: no status stage", type, req);
    CHECK(!(c.csr0 & CSR0_RXPKTRDY_) || stalled, "request %02x: setup not serviced", req);
    if (stalled) {
        usb_poll();                         /* clears SENTSTALL */
        CHECK(!(c.csr0 & CSR0_SENTSTALL_), "SENTSTALL not cleared");
        return -1;
    }
    CHECK(in_n <= length, "request %02x: %u bytes for wLength %u", req, in_n, length);
    if (in_n < length && in_n && in_n % 64 == 0)
        CHECK(last_packet == 0, "short transfer ending on a full packet without a ZLP");
    return in_n;
}

static void check_config(const uint8_t *d, unsigned n)
{
    unsigned off = 0, ifaces = 0, eps = 0, ms_total = 0, ms_start = 0, in_ms = 0;
    CHECK(n == (unsigned)(d[2] | d[3] << 8), "wTotalLength %u, sent %u", d[2] | d[3] << 8, n);
    while (off < n) {
        unsigned len = d[off], type = d[off + 1];
        CHECK(len >= 2 && off + len <= n, "descriptor at %u: bad length %u", off, len);
        if (type == 4) {
            ifaces++;
            in_ms = d[off + 5] == 1 && d[off + 6] == 3;
            if (d[off + 5] == 8)
                CHECK(d[off + 2] == 2 && d[off + 6] == 6 && d[off + 7] == 0x50, "MSC interface");
        } else if (type == 5) {
            eps++;
            CHECK((d[off + 4] | d[off + 5] << 8) == 64, "endpoint size");
        }
        if (in_ms && type == 0x24 && d[off + 2] == 1 && d[off + 5] | d[off + 6]) {
            ms_total = d[off + 5] | d[off + 6] << 8;
            ms_start = off;
        }
        off += len;
    }
    CHECK(ifaces == d[4], "bNumInterfaces %u, found %u", d[4], ifaces);
    CHECK(eps == N_EPS, "endpoints %u", eps);
    CHECK(ms_start + ms_total == (N_IFACES == 3 ? n - 23 : n), "MS class descriptors end at %u", ms_start + ms_total);
}

#ifdef USB_MSC
/* --- the disk's host: bulk-only transport on EP2 --- */
static void pump(void)
{
    msc_poll(1000);
}

static void bulk_out(const uint8_t *p, unsigned n)
{
    unsigned polls;
    memcpy(c.ep[2].rx, p, n);
    c.ep[2].rx_n = n;
    c.ep[2].rx_pos = 0;
    c.ep[2].rxcsr |= 1;
    for (polls = 0; polls < 100 && c.ep[2].rxcsr & 1; polls++)
        pump();
    CHECK(!(c.ep[2].rxcsr & 1), "EP2 OUT packet not taken");
}

static unsigned bulk_in(uint8_t *dst)
{
    unsigned polls, n;
    for (polls = 0; polls < 100 && !(c.ep[2].txcsr & 1); polls++)
        pump();
    CHECK(c.ep[2].txcsr & 1, "no EP2 IN packet");
    n = c.ep[2].tx_n;
    memcpy(dst, c.ep[2].tx, n);
    c.ep[2].tx_n = 0;
    c.ep[2].txcsr &= ~1;
    return n;
}

static uint32_t residue;

/* One SCSI command: the CBW, `len` bytes of data in (to data) or out (from data), the CSW.
 * Returns the CSW status. */
static int scsi(const uint8_t *cb, unsigned cblen, int in, uint32_t len, uint8_t *data)
{
    static uint32_t tag = 0x1000;
    uint8_t w[64];
    uint32_t done = 0;
    unsigned n;
    memset(w, 0, 31);
    memcpy(w, "USBC", 4);
    tag++;
    memcpy(w + 4, &tag, 4);
    memcpy(w + 8, &len, 4);
    w[12] = in ? 0x80 : 0;
    w[14] = cblen;
    memcpy(w + 15, cb, cblen);
    bulk_out(w, 31);
    while (done < len) {
        if (in) {
            n = bulk_in(w);
            CHECK(n == 64 || done + n == len, "short IN packet %u at %u of %u", n, done, len);
            memcpy(data + done, w, n);
        } else {
            n = len - done < 64 ? len - done : 64;
            bulk_out(data + done, n);
        }
        done += n;
    }
    n = bulk_in(w);
    CHECK(n == 13 && !memcmp(w, "USBS", 4) && !memcmp(w + 4, &tag, 4), "CSW (%u bytes)", n);
    memcpy(&residue, w + 8, 4);
    return w[12];
}

static int rw10(uint8_t op, uint32_t lba, unsigned blocks, uint8_t *data)
{
    uint8_t cb[10] = { op, 0, lba >> 24, lba >> 16, lba >> 8, lba, 0, blocks >> 8, blocks };
    return scsi(cb, 10, op == 0x28, blocks * 512, data);
}

static uint8_t sense(uint8_t *asc)
{
    uint8_t r[18], cb[6] = { 0x03, 0, 0, 0, 18, 0 };
    CHECK(scsi(cb, 6, 1, 18, r) == 0 && r[0] == 0x70, "REQUEST SENSE");
    *asc = r[12];
    return r[2];
}

static void msc_tests(const char *flash_path, const char *disk_path, const char *out_path)
{
    static uint8_t want[8u << 20], back[128 * 512], low[0x800000 + 0x7000];
    uint8_t r[256], asc;
    unsigned lba, k, nw = 0, polls;
    FILE *fp = fopen(flash_path, "rb");
    CHECK(fp && fread(flash, 1, sizeof flash, fp) == sizeof flash, "read %s", flash_path);
    fclose(fp);
    fp = fopen(disk_path, "rb");
    CHECK(fp && fread(want, 1, sizeof want, fp) == sizeof want, "read %s", disk_path);
    fclose(fp);
    memcpy(low, flash, sizeof low);
    spiflash_init();

    CHECK(control(0xA1, 0xFE, 0, 2, 1) == 1 && in_data[0] == 0, "GET_MAX_LUN");
    CHECK(control(0x21, 0xFF, 0, 2, 0) == 0, "bulk-only reset");
    CHECK(control(0xA1, 0xFE, 0, 0, 1) == -1, "GET_MAX_LUN to interface 0 must stall");
    CHECK(control(0x02, 1, 0, 0x82, 0) == 0, "CLEAR_FEATURE(ENDPOINT_HALT) EP2 IN");

    CHECK(scsi((uint8_t[]){ 0x12, 0, 0, 0, 36, 0 }, 6, 1, 36, r) == 0 && !memcmp(r + 8, "Homebrew", 8)
          && r[1] == 0x80, "INQUIRY");
    CHECK(scsi((uint8_t[]){ 0x12, 1, 0x80, 0, 255, 0 }, 6, 1, 255, r) == 1 && residue == 255, "INQUIRY VPD fails");
    CHECK(sense(&asc) == 5 && asc == 0x24, "sense after VPD");
    CHECK(sense(&asc) == 0, "sense cleared");
    CHECK(scsi((uint8_t[]){ 0x00, 0, 0, 0, 0, 0 }, 6, 0, 0, 0) == 0, "TEST UNIT READY");
    CHECK(scsi((uint8_t[]){ 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, 10, 1, 8, r) == 0
          && r[0] == 0 && r[1] == 0 && r[2] == 0x3F && r[3] == 0xFF && r[6] == 2 && r[7] == 0, "READ CAPACITY");
    CHECK(scsi((uint8_t[]){ 0x1A, 0, 0x3F, 0, 192, 0 }, 6, 1, 192, r) == 0 && residue == 188 && r[0] == 3
          && r[2] == 0, "MODE SENSE (6), padded");
    CHECK(scsi((uint8_t[]){ 0x03, 0, 0, 0, 96, 0 }, 6, 1, 96, r) == 0 && residue == 78, "REQUEST SENSE 96");
    CHECK(scsi((uint8_t[]){ 0xA0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, 12, 1, 0, 0) == 1, "unknown command fails");
    CHECK(sense(&asc) == 5 && asc == 0x20, "sense: invalid opcode");
    CHECK(rw10(0x28, 16383, 2, back) == 1 && sense(&asc) == 5 && asc == 0x21, "READ past the end fails");
    printf("SCSI: INQUIRY, sense, capacity, mode sense, padding, errors\n");

    /* the MBR area is write protected; the guard holds through the disk */
    memset(back, 0, 512);
    CHECK(rw10(0x2A, 0, 1, back) == 1 && sense(&asc) == 7 && asc == 0x27, "WRITE to LBA 0 refused");
    CHECK(!memcmp(flash, low, sizeof low), "flash below 0x807000 changed");

    /* make the disk the new image, writing only the blocks that differ, in runs */
    for (lba = 0; lba < MSC_BLOCKS; ) {
        if (!memcmp(flash + MSC_DISK + lba * 512, want + lba * 512, 512)) {
            lba++;
            continue;
        }
        for (k = 1; k < 128 && lba + k < MSC_BLOCKS
                 && memcmp(flash + MSC_DISK + (lba + k) * 512, want + (lba + k) * 512, 512); k++)
            ;
        CHECK(lba * 512 + MSC_DISK >= 0x807000, "the new image differs below 0x807000 (LBA %u)", lba);
        CHECK(rw10(0x2A, lba, k, want + lba * 512) == 0 && residue == 0, "WRITE (10) LBA %u + %u", lba, k);
        nw += k;
        lba += k;
    }
    CHECK(scsi((uint8_t[]){ 0x35, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, 10, 0, 0, 0) == 0, "SYNCHRONIZE CACHE");
    for (lba = 0; lba < MSC_BLOCKS; lba += 128) {
        CHECK(rw10(0x28, lba, 128, back) == 0 && residue == 0, "READ (10) LBA %u", lba);
        CHECK(!memcmp(back, want + lba * 512, sizeof back), "read back differs at LBA %u", lba);
    }
    CHECK(!memcmp(flash + MSC_DISK, want, sizeof want), "flash differs from the new image");
    CHECK(!memcmp(flash, low, 0x800000), "flash below the disk changed");
    printf("disk: %u blocks written (%lu erases), all 16384 read back equal\n", nw, erases);

    /* a read is no mount: every computer reads a disk it is shown */
    msc.mounted = 0;
    CHECK(rw10(0x28, 100, 1, back) == 0 && !msc.mounted, "a read counted as a mount");
    CHECK(rw10(0x2A, 100, 1, back) == 0 && msc.mounted, "a write isn't a mount");

    /* eject: no medium until plugged in again */
    CHECK(scsi((uint8_t[]){ 0x1B, 0, 0, 0, 2, 0 }, 6, 0, 0, 0) == 0 && msc.ejected && !msc.mounted, "eject");
    CHECK(scsi((uint8_t[]){ 0x00, 0, 0, 0, 0, 0 }, 6, 0, 0, 0) == 1 && sense(&asc) == 2 && asc == 0x3A,
          "after the eject: no medium");
    bus_reset();
    CHECK(control(0x00, 5, 7, 0, 0) == 0 && control(0x00, 9, 1, 0, 0) == 0, "configured again");
    for (polls = 0; polls < 3; polls++)
        pump();
    CHECK(scsi((uint8_t[]){ 0x00, 0, 0, 0, 0, 0 }, 6, 0, 0, 0) == 0 && !msc.ejected, "plugged in again: ready");

    fp = fopen(out_path, "wb");
    CHECK(fp && fwrite(flash, 1, sizeof flash, fp) == sizeof flash, "write %s", out_path);
    fclose(fp);
}
#endif

int main(int argc, char **argv)
{
    uint8_t m[3];
    int n;

    CHECK(usb_init(), "usb_init");
    CHECK(c.power & 0x40, "SOFTCONN not set");
    CHECK(c.ep[1].txfifosz == 3 && c.ep[1].rxfifosz == 3, "EP1 FIFO sizes");

    bus_reset();
    n = control(0x80, 6, 0x0100, 0, 64);    /* Linux asks for 64 first, at address 0 */
    CHECK(n == 18 && in_data[0] == 18 && in_data[1] == 1 && in_data[7] == 64, "device descriptor (64)");
    bus_reset();
    CHECK(control(0x00, 5, 7, 0, 0) == 0, "SET_ADDRESS");
    CHECK(addr_at_status == 0, "FADDR changed before the status stage");
    CHECK(c.faddr == 7 && usb.addr == 7, "FADDR %u after SET_ADDRESS", c.faddr);
    CHECK(control(0x80, 6, 0x0100, 0, 18) == 18, "device descriptor");
    CHECK(control(0x80, 6, 0x0600, 0, 10) == -1, "device qualifier must stall");
    CHECK(control(0x80, 6, 0x0200, 0, 9) == 9 && in_data[2] == CONFIG_LEN, "config header");
    n = control(0x80, 6, 0x0200, 0, 0xFF);
    CHECK(n == CONFIG_LEN && packets == 2, "config: %d bytes in %u packets", n, packets);
    check_config(in_data, n);
    CHECK(control(0x80, 6, 0x0200, 0, 64) == 64, "config cut to wLength 64");
    CHECK(control(0x80, 6, 0x0300, 0, 0xFF) == 4 && in_data[2] == 0x09 && in_data[3] == 0x04, "string 0");
    CHECK(control(0x80, 6, 0x0302, 0x409, 0xFF) == 22 && in_data[1] == 3, "string 2");
    CHECK(control(0x80, 6, 0x0301, 0x409, 0xFF) == 18, "string 1");
    CHECK(control(0x80, 6, 0x0303, 0x409, 0xFF) == 26, "string 3 (serial)");
    CHECK(control(0x80, 6, 0x0304, 0x409, 0xFF) == -1, "string 4 must stall");
    CHECK(control(0x00, 9, 1, 0, 0) == 0 && usb.config == 1, "SET_CONFIGURATION");
    CHECK(control(0x80, 8, 0, 0, 1) == 1 && in_data[0] == 1, "GET_CONFIGURATION");
    CHECK(control(0x80, 0, 0, 0, 2) == 2, "GET_STATUS");
    CHECK(control(0x01, 11, 0, 1, 0) == 0, "SET_INTERFACE 1 alt 0");
    CHECK(control(0x21, 0x0A, 0, 0, 0) == -1, "class request must stall");
    printf("enumeration: address %u, configuration %u, %u setups, %u stalls\n",
           usb.addr, usb.config, usb.setups, usb.stalls);

    /* MIDI from the host: note on, note off in one packet */
    memcpy(c.rx1, (uint8_t[]){ 0x09, 0x90, 0x3C, 0x64, 0x08, 0x80, 0x3C, 0x00 }, 8);
    c.rx1_n = 8;
    c.rx1_pos = 0;
    c.rxcsr1 |= 1;
    CHECK(midi_read(m) == 3 && m[0] == 0x90 && m[1] == 0x3C && m[2] == 0x64, "MIDI in: note on");
    CHECK(midi_read(m) == 3 && m[0] == 0x80, "MIDI in: note off");
    CHECK(midi_read(m) == 0 && !(c.rxcsr1 & 1), "MIDI in: packet released");

    /* MIDI to the host */
    midi_send(0x90, 60, 100);
    midi_send(0xB0, 20, 1);
    midi_flush();
    CHECK(c.txcsr1 & 1 && c.tx1_n == 8, "MIDI out: one 8-byte packet queued");
    CHECK(!memcmp(c.tx1, (uint8_t[]){ 0x09, 0x90, 60, 100, 0x0B, 0xB0, 20, 1 }, 8), "MIDI out bytes");
    c.txcsr1 &= ~1;                         /* the host took it */
    c.tx1_n = 0;

#ifdef USB_MSC
    CHECK(argc == 4, "usage: usb_test FLASH.img NEWDISK.img OUT.img");
    CHECK(c.ep[2].txfifoaddr == 24 && c.ep[2].rxfifoaddr == 32 && c.ep[1].txfifoaddr == 8
          && c.ep[1].rxfifoaddr == 16, "FIFO addresses");
    msc_tests(argv[1], argv[2], argv[3]);
#else
    (void)argc;
    (void)argv;
#endif
    bus_reset();
    CHECK(usb.config == 0 && usb.addr == 0, "a bus reset deconfigures");
    printf("PASS: USB enumeration and MIDI both ways\n");
    return 0;
}
