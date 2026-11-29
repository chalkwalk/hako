<!-- SPDX-License-Identifier: MIT -->
# The launcher

A menu of apps on the unit. The flashed [loader](../loader/README.md) starts it as `APP.BIN`; it
starts the apps, from the unit's disk, from a USB stick, or over USB MIDI straight into RAM.

    make disk           # work/disk/: the launcher as APP.BIN, and STOCK/

Copy all of `work/disk/` to the root of the unit's disk (boot menu, **USB MSC**), next to
`ELZ_1.BIN`.

## Using it

- **Power-on** shows the splash while the default app loads: the last one started from the menu,
  kept in `LAUNCH.TXT`. **Hold MENU** while switching on for the menu instead. With no default,
  the menu shows. A default app that hangs while starting comes back to the menu by itself, in
  4 s to half a minute (its own start-up guards, `sdk/app.h`); the menu then says "app hung:
  stopped".
- **The menu**: the apps, sorted, with sizes; the default has a `*`. TYPE encoder or UP/DOWN
  chooses, OK starts it (and makes it the default).
- **An app's own folder**: an app is a folder holding its `NAME.APP` and everything of its own
  (`SYNTH/`: `SYNTH.APP`, its sounds, and `DATA/` for what it writes). The menu shows the folder's
  name; one app a folder, 8.3 names on the internal disk. Starting one, the launcher tells the app
  its file (`sdk/launch.h`, the home record: `1:/SYNTH/SYNTH.APP`); the app keeps to its folder by
  convention, not by force. `*.APP` files in the root still list and run. **MINUS on a folder's
  app, then OK** empties its `DATA/`: the app as it came (any other key: not reset).
- **Back to the menu from an app**: **three quick clicks of the power button** (each press
  20-500 ms, all three within 1.5 s; holding 1 s still switches off), in apps that use
  `sdk/reload.h`.
- **Back to the app as it was**: after three clicks from an app built with `APP_RESUME`
  (`sdk/resume.h`), the menu's first line is **`< back to NAME`**, selected: OK returns to it
  exactly as it was. It goes once anything else is started or sent over MIDI.
- **Adding apps**: while the menu shows, the unit is a USB disk (and USB MIDI) for the computer:
  copy an app's folder over, eject, and the list is read again. 8.3 names only (`SYNTH.APP`, not
  `My Synth.app`).
- **Apps on a USB stick**: with no computer on the USB port, the menu turns the port into a host
  after half a second. Plug in a stick (FAT, through an OTG adapter): its apps are listed after the
  internal ones, in cyan, marked `usb`. Choosing one makes it the default; at power-on the launcher
  then waits up to 3 s for the stick and shows the menu if it isn't there. While the stick is the
  host, the computer can't talk to the unit.
- **Replacing the running app**: with an app that uses `reload.h` running, copy a new version of
  its own file and eject: it restarts into the new version.

## From the computer, over USB MIDI

    hako run work/apps/06-template/APP.BIN      # run from RAM: nothing is written
    hako install work/apps/06-template/APP.BIN --as TEMPLATE.APP   # to TEMPLATE/TEMPLATE.APP
    hako install SOUNDS.BIN --as SYNTH/DATA/SOUNDS.BIN             # a file in an app's folder
    hako open TEMPLATE                          # start it, as if picked in the menu
    hako menu                                   # back to the menu

`hako run` is the quick way to try a build: power-on still starts the default app. If an app that
uses `reload.h` is running, `hako` asks it to go to the menu first and waits for the unit to come
back on USB. A browser with Web MIDI (Chrome, Edge) can do the same: the site's Apps page
(`website/static/apps/`) for apps in catalogues, or `tools/web/sendapp.html` served on localhost
for a file of your own.

`install` writes `NAME.APP` (into its folder, `NAME/NAME.APP`) or `FOLDER[/SUB/...]/FILE.EXT` inside
an app's folder (A-Z 0-9 _ -; folders 8 characters, a file's name up to 15, 128 in all; launcher
7 took two folders and 32 at most), never `APP.BIN` (the
launcher) or anything loose in the root. `open` does not make the app the power-on default. Neither
works while the computer has the USB disk mounted (eject it).

The protocol is in [`sdk/appsysex.h`](../sdk/appsysex.h): a header message, 512-byte chunks each
acknowledged, then RUN, which checks the CRC first. A refused transfer says why on the unit and
to the computer ("CRC mismatch", "bad address, size or entry", ...). From launcher 8, FREE asks
how much room the disk has (KB free and the cluster size) and, given a path, what that file takes
now, so the Apps page can refuse a set of files that won't fit before it writes any, counting the
files an update replaces. A file the disk can't hold is removed, not left cut short; the Apps page
sends the app last, so an install that stops half way puts no app in the menu.

## How it works

- The launcher is linked at **0xC3F00000**, the top 1 MB of DDR, above where apps load
  (0xC1800000-0xC3F00000), so it can load an app without overwriting itself.
- An app file is an `APP.BIN` with another name, either as built (format 1) or kept small (format
  2, `hako pack --lz4`: the block as one LZ4 block, about half the bytes). The launcher reads a
  format 2 file just above where the image will end, unpacks it down to its address
  (`sdk/lz4.h`) and checks the CRC of what came out. `APP.BIN` itself stays format 1: the
  flashed loader knows no other.
- **The mailbox** (`sdk/launch.h`): 64 bytes at 0xC17FF000, between the loader and the apps,
  guarded by a magic number and a checksum (after power-on DDR holds noise). The launcher writes
  the running app's name and header; an app writes "menu" or "run this again" and jumps to the
  loader.
