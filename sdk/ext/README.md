# Third-party code

Kept apart from our own SDK and built as libraries (`work/lib/*.lib`, see the Makefile's
`LIBS_<app>`), so each keeps its licence and an app links only what it uses. Both licences
are permissive and compatible with MIT, Apache-2.0 and GPL apps.

| directory | what | version | licence | source |
|-----------|------|---------|---------|--------|
| `tinyusb/` | TinyUSB, host side only: core, hub, MSC, MIDI, the Mentor MUSB host driver | 0.21.0 (dae3f9a) | MIT (`tinyusb/LICENSE`) | github.com/hathach/tinyusb |
| `fatfs/` | FatFs: FAT12/16/32 and exFAT | R0.16 (ff16.zip, sha256 99f7dc1f…449e) | FatFs licence, 1-clause BSD style (`fatfs/LICENSE.txt`) | elm-chan.org/fsw/ff |

Only the files used are copied. The glue is ours: `sdk/usbhost/` (TinyUSB's configuration
and the C6748 register map), `sdk/usbhost.h`, `sdk/ffdisk.h`.

## Changes to the upstream files

**TinyUSB** `src/portable/mentor/musb/hcd_musb.c` (the driver is written for TI's TM4C, the
same MUSB core; `sdk/usbhost/TM4C123.h` stands in for the TM4C's device header):

1. The pipe arrays are sized by `HCD_ATTR_ENDPOINT_MAX - 1` instead of 7: the C6748's USB0
   has four endpoints besides EP0.
2. The interrupt status comes from `MUSB_HCD_INT_STATUS()` when a port defines it: on the
   C6748 the core's flags are read and cleared in the wrapper (INTSRCR/INTCLRR at
   0x01E00020/28), as TI's StarterWare and Linux's da8xx glue do.
3. The two register-block structs use `MUSB_HW_PACKED` (default `TU_ATTR_PACKED`): the
   blocks are naturally aligned, and unpacked the TI compiler writes 16-bit registers
   (TXMAXP, RXMAXP) with one 16-bit store instead of two byte stores.
4. Bulk pipes get no NAK limit (TXINTERVAL/RXINTERVAL 0, not the endpoint's bInterval), and a
   NAK timeout, if one comes, is retried (RX: REQPKT again; TX: the flag cleared, the packet
   sent again) instead of being taken as data (2026-11-18: a USB stick's reads stalled, now
   and then, till the 5 s timeout). The last RXCSRL, the device's bInterval and the count of
   retries are kept in `musb_elz_*` for sdk/usbhost.h to show. An RX error (no answer to three
   IN tokens: RXCSRL 04, seen on the unit with a stick) is asked again up to three times before
   the transfer fails; `musb_elz_rxerr` counts them. Full speed only (HSENAB left clear;
   `MUSB_ELZ_HIGH_SPEED=1` for high speed): at high speed the reads failed now and then.
5. `class/msc/msc_host.c`: the data stage's result and length were ignored, and a status stage
   that failed left the last command's CSW in place (the tag is always "TUSB"), so a broken read
   ended in success with wrong bytes. Now a failed or short data stage, or a status that failed,
   came short, or has the wrong signature or tag, fails the command (CSW status 2, phase error);
   sdk/usbhost.h sends a failed read or write again, twice at most.

Everything else in `tinyusb/src` is as released, plus `class/audio/audio.h` (needed by
`midi_host.h`).

**FatFs** `ffconf.h` only (it is the configuration file): `FF_USE_FIND 1`,
`FF_CODE_PAGE 437`, `FF_USE_LFN 1`, `FF_VOLUMES 2`, `FF_FS_EXFAT 1`, `FF_FS_NORTC 1`
(`FF_NORTC_YEAR 2026`). Line endings converted to LF.
