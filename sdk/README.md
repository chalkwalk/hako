<!-- SPDX-License-Identifier: MIT -->
# The SDK

Bare-metal C99 for the Sonicware ELZ_1: a TI TMS320C6748 DSP at 372 MHz, 64 MB of DDR2, a
240x320 screen, 37 keys and buttons, five encoders, a stereo codec, USB. No operating system and
nothing of the stock firmware at run time: an app owns the whole unit while it runs. Every part is
a header; an app includes `app.h` and what else it uses, and is one or more `.c` files.

An app is linked at **0xC1800000** (`gcc/app.ld`, up to 39 MB) and packed as `APP.BIN`
(`hako pack`). The [loader](../loader/README.md) starts the [launcher](../launcher/README.md), and
the launcher starts apps from the disk, a USB stick, or straight into RAM over USB MIDI
(`hako run`).

Start with [the examples](../examples/README.md); `app.h`'s opening comment is the contract every
app keeps (the start-up within 28 s, `app_service()` every few ms).

## What is here

| Header | What |
|---|---|
| `app.h` | the foundation: `app_begin()`, `app_service()` (USB, the power button, the watchdog, lab mode), `app_halt()` |
| `lcd.h`, `text.h`, `font15.h`, `fmt.h`, `fb.h`, `logo.h` | the panel; text and a console that draws a little at a time; a fast formatter; a RAM framebuffer sent in changed runs |
| `controls.h` | keys, buttons and encoders as events; the LEDs; `key_semitone()` |
| `audio_hw.h`, `audio_dma.h`, `audio_ring.h` | the codec: `audio_block()`/`audio_done()`, 64 frames at 48 kHz, the input too |
| `clock.h` | tempo and transport: internal, MIDI clock, SYNC IN/OUT, as events within each block |
| `usbdev.h`, `usbmidi.h`, `usbmsc.h` | USB device: class-compliant MIDI and the internal disk for the computer |
| `usbhost.h`, `usbhost/`, `ext/tinyusb` | USB host through TinyUSB: hubs, sticks, MIDI devices (`LIBS_app := usbhost`) |
| `spiflash.h`, `spiflash_wr.h` | the SPI flash; writes kept inside the disk's area, never the boot, preset or system regions |
| `fat.h`, `fatw.h` | the internal disk's FAT16: read, and write files in its root |
| `ffdisk.h`, `ext/fatfs` | FatFs on the internal disk ("1:") and a stick ("0:"): long names, folders (`LIBS_app := fatfs`) |
| `flashbg.h` | disk writes a step at a time between audio blocks, so nothing waits for an erase |
| `wav.h`, `flac.h`, `lz4.h` | reading WAV and packed sample banks; LZ4 (format 2 apps) |
| `launch.h`, `reload.h`, `resume.h` | the launcher's mailbox; three clicks back to it; back to the app as it was (`APP_RESUME`) |
| `appsysex.h` | apps over USB MIDI SysEx: run from RAM, install, open (`hako run`, `install`, `open`) |
| `lab.h`, `lcd_shadow.h` | lab mode: the computer presses controls and reads the screen (`hako press`, `hako screen`) |
| `watchdog.h`, `rescue.h` | the watchdog and the soft restart that brings the launcher back after a hang |
| `cc.h` | registers, the cycle counter, the compiler's few needs |
| `gcc/` | start-up (`crt0.S`, `start.c`) and the link script; `cmath` for C++ |

The tests in `tests/host/` build the parts that are plain C for the computer; `tests/unit/` run
the examples on the unit.
