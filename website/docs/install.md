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
3. Copy Hako's `ELZ_1.BIN` to the root of the disk, and everything in the zip's `disk/` folder
   next to it: `APP.BIN` (the launcher), the app folders, `STOCK/`.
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

1. Download the ELZ_1 firmware from Sonicware's website: a zip with `ELZ_1.bin` inside.
2. While the launcher's menu shows, copy `ELZ_1.bin` into the `STOCK/` folder on the unit's disk
   and eject. Or, with Hako's tools: `hako stock THE.zip`.
3. Choose **STOCK** in the menu. It reads the file for about 4 s, then Sonicware's screen appears.

STOCK is now the default, so the unit starts the stock instrument at power-on. **Hold MENU**
while switching on for Hako's menu; choose another app there to make it the default instead.
The same file takes the unit back to stock for good: [Going back](./going-back.md).
