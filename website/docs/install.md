---
sidebar_position: 2
title: Install
---

<!-- SPDX-License-Identifier: MIT -->

You need an original ELZ_1, a USB cable, and a computer that can copy files to a USB disk.

:::note Before the first release
There is no release zip yet. Until there is, build the files from the repository
(`make image disk`, see the [Tutorial](./tutorial.md)): `work/image/ELZ_1.BIN` is the loader and
`work/disk/` is what goes on the disk.
:::

## 1. Flash the loader

1. Switch the unit on while holding **OSCILLATOR**: the boot menu.
2. Choose **USB MSC**. The unit's disk appears on the computer.
3. With Hako's tools: `hako setup`. It keeps Sonicware's `ELZ_1.bin` (your last update's, if it is
   still in the root) by moving it into `STOCK/`, then copies Hako on, touching nothing else.
   By hand: if the disk already has an `ELZ_1.bin` in its root, it is most likely Sonicware's, left there
   by your last firmware update: keep it for step 3 below by moving it into the `STOCK/` folder
   (make the folder) instead of overwriting it. Then copy Hako's `ELZ_1.BIN` to the root of the
   disk, and everything in the zip's `disk/` folder next to it: `APP.BIN` (the launcher), the app
   folders, `STOCK/`.
4. Eject the disk on the computer, then choose **SYSTEM UPDATE** on the unit.
5. It flashes and restarts. You see `Hako loader 0.2.0` for a moment, then the splash, then the
   launcher's menu.

## 2. The launcher

- **TYPE** or **UP/DOWN** chooses an app, **OK** starts it. It becomes the default: next time the
  unit starts straight into it.
- **Hold MENU** while switching on to get the menu instead of the default app.
- **Three quick clicks of the power button** go back to the menu from any app built with the SDK.
  Holding the button for a second still switches off.
- **More apps:** while the menu shows, the unit is a USB disk for the computer. Copy an app's
  folder (say `SYNTH/` with `SYNTH.APP` inside) to the root, eject, and it appears in the list.
  Names are 8.3: `SYNTH.APP`, not `My Synth.app`.
- **A USB stick:** with no computer on the USB port, plug in a stick (FAT, through a USB OTG
  adapter): its apps are listed after the unit's own, marked `usb`.
- **MINUS on an app, then OK** empties its `DATA/` folder: the app as it came, its own saved
  files gone.

## 3. Keep the stock instrument (recommended)

Hako can start Sonicware's own firmware from the disk, so the unit stays the synth it was and
gains the platform beside it. Nothing more is flashed.

1. You need Sonicware's `ELZ_1.bin` in the `STOCK/` folder on the unit's disk. If you moved it
   there in step 1, that's done. Otherwise download the firmware from Sonicware's website (a zip
   with `ELZ_1.bin` inside) and, while the launcher's menu shows, copy `ELZ_1.bin` into `STOCK/`
   and eject.
2. STOCK is tested with **v7.0**, Sonicware's last release; if yours is older, download v7.0. With
   Hako's tools, `hako stock --check THE.zip` (or `ELZ_1.bin`) tells you which version a file is,
   by its checksum, and `hako stock THE.zip` puts it on the unit. With the unit's disk mounted,
   `hako stock` alone moves the `ELZ_1.bin` in its root into `STOCK/` if it is Sonicware's.
3. Choose **STOCK** in the menu. It reads the file for about 4 s, then Sonicware's screen appears.
   The stock firmware's USB MIDI is its own setting (off until you set it), as always.

STOCK is now the default, so the unit starts the stock instrument at power-on. **Hold MENU**
while switching on for Hako's menu; choose another app there to make it the default instead.
The same file takes the unit back to stock for good: [Going back](./going-back.md).
