---
slug: /install
sidebar_position: 2
title: Install
---

<!-- SPDX-License-Identifier: MIT -->

You need an original ELZ_1, a USB cable, and a computer that can copy files to a USB disk.

:::note Before the first release
There is no release zip yet. Until there is, build the files from the repository
(`make image disk`, see the [Tutorial](../developers/tutorial.md)): `work/image/ELZ_1.BIN` is the loader and
`work/disk/` is what goes on the disk.
:::

## 1. Flash the loader

1. Switch the unit on while holding **OSCILLATOR**: the boot menu.
2. Choose **USB MSC**. The unit's disk appears on the computer.
3. With Hako's tools: `hako setup`. It keeps Sonicware's `ELZ_1.bin` (your last update's, if it is
   still in the root) by moving it into `STOCK/`, then copies Hako on, touching nothing else.
   By hand: if the disk already has an `ELZ_1.bin` in its root, it is most likely Sonicware's, left there
   by your last firmware update: keep it for [the stock synth](./keep-stock.md) by moving it into the `STOCK/` folder
   (make the folder) instead of overwriting it. Then copy Hako's `ELZ_1.BIN` to the root of the
   disk, and everything in the zip's `disk/` folder next to it: `APP.BIN` (the launcher) and
   `STOCK/`. Apps come after, the ones you choose ([Get apps](./apps.md)).
4. Eject the disk on the computer, then choose **SYSTEM UPDATE** on the unit.
5. It flashes and restarts. You see `Hako loader 0.2.0` for a moment, then the splash, then the
   launcher's menu.

## 2. The launcher

- **TYPE** or **UP/DOWN** chooses an app, **OK** starts it. It becomes the default: next time the
  unit starts straight into it.
- **Hold MENU** while switching on to get the menu instead of the default app.
- **Three quick clicks of the power button** go back to the menu from any app built with the SDK.
  Holding the button for a second still switches off.
- **More apps:** from the browser on the [Apps page](./apps.md), or by copying an app's folder to
  the unit's disk ([by hand](./copying-apps.md)).
- **A USB stick:** with no computer on the USB port, plug in a stick (FAT, through a USB OTG
  adapter): its apps are listed after the unit's own, marked `usb`.
- **MINUS on an app, then OK** empties its `DATA/` folder: the app as it came, its own saved
  files gone.

## Next

Keep Sonicware's instrument a menu pick away: [Keep the stock synth](./keep-stock.md). Then
[get some apps](./apps.md).
