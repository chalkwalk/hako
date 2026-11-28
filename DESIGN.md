<!-- SPDX-License-Identifier: MIT -->
# Design

## §1 The boot chain

Power-on runs the unit's bootloader, which keeps its boot menu (hold OSCILLATOR: USB MSC, SYSTEM
UPDATE) and copies the flashed program into DDR. With Hako that program is the **loader**
(`loader/`, 16 KB at 0xC141B480): it mounts the internal disk read-only, reads `APP.BIN` from its
root to the address in its header, checks the CRC and jumps. `APP.BIN` is the **launcher**, which
shows the splash, starts the default app (or the menu, with MENU held) and from then on is what an
app returns to. The loader is the only thing flashed; everything above it is a file (PRINCIPLES §2).

**STOCK** (`stock/`) is an app that does the bootloader's job for the owner's own Sonicware update
file, `STOCK/ELZ_1.BIN`: it copies the SYSTEM part's sections into place (below the loader's address, so never a loader image) and jumps to
its entry, after putting back what the stock firmware expects of a power-on (the PRU holding the
power line through its start-up, the panel's window, the LCD controller, USB0 and McASP0 reset).
It runs from the disk only: a RAM-run starts the watchdog, which the stock firmware doesn't kick.

## §2 Memory

| From | To | What |
|---|---|---|
| 0xC141B480 | 0xC151B480 | the loader (and its stack); nothing below it is used |
| 0xC17FF000 | 0xC1800000 | the mailbox (launch.h): the running app, the home record, the resume record |
| 0xC1800000 | 0xC3F00000 | the app: 39 MB, its code, data, `.bss` and `.noinit` |
| 0xC3F00000 | 0xC4000000 | the launcher, at the top, so it can load an app under itself |

DDR keeps its contents across a soft restart but holds noise after power-on: every record in it
carries a magic number and a checksum.

## §3 The app file

`APP.BIN` (`tools/hako/appfile.py`): a 32-byte header (`eapp`, format, load address, size, entry,
CRC-32 of the block) and the block, the app's memory from its lowest to its highest address with
`.bss` stored as zeros. Format 2 keeps the header and stores the block as LZ4 (about half the
size), for the disk; the launcher unpacks it in place. The loader reads format 1 only.

The update file the boot menu flashes (`tools/hako/image.py`): a container with one SYSTEM entry,
whose image is the loader's segments and its entry point.

## §4 An app's life

`app_begin()` brings up the board, the screen, the controls, the flash and its disk, and the
timer interrupt that guards the start-up. The first `app_service()` ends the start-up; from then
on the app calls it every few milliseconds, and it does USB (MIDI, the disk for the computer,
SysEx for `hako`), the power button and lab mode. From the timer interrupt, every 100 ms whatever
the app is doing: the power button held 2 s switches off; a start-up longer than 28 s, or no
`app_service()` for 4 s, restarts softly into the launcher's menu. So an app that hangs comes back
by itself, and three quick power clicks always reach the menu.

An app keeps its files in its own folder, `NAME/NAME.APP` beside its data; the launcher tells it
where (the home record), and `hako install` writes there.

## §5 The computer's side

Over USB MIDI with SysEx (manufacturer ID 0x7D, then "ELZ"): the launcher receives an app into
RAM and runs it, writes a file to the disk, or starts an app from the disk (`sdk/appsysex.h`);
an app passes these on by going to the menu first (`reload.h`). Lab mode (`sdk/lab.h`) lets the
computer press controls, read the console's text, take screenshots and stream the screen as
video. `hako` (`tools/hako/`) is one command over a small Python library that other tools can
import (`hako.unit`, `hako.lab`, `hako.testing`).

## §6 Audio

The codec runs at 48 kHz, 32-bit stereo in and out, through EDMA in blocks of 64 frames
(1.33 ms). `audio_block()` returns the next block to fill once it may be written, and
`audio_done()` hands it over; everything else in the main loop fits between blocks (§3 of the
principles), so the screen is drawn a few characters, or a few rows of a framebuffer, at a time.

## §7 Tests

`tests/host/`: the SDK's plain-C parts and the tools, on the computer (`make test`).
`tests/unit/`: each example RAM-run on the unit and driven over lab mode (`hako test`).
