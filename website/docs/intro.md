---
sidebar_position: 1
slug: /intro
title: What Hako is
---

<!-- SPDX-License-Identifier: MIT -->

Hako is a firmware platform for the **Sonicware ELZ_1** synthesizer: a small loader you flash
once with the unit's own SYSTEM UPDATE, a launcher that starts apps, and an SDK for writing them.

- **For owners:** install it, then try the apps people write: copy them to the unit's disk or a
  USB stick and pick one from the menu. With your own copy of Sonicware's firmware in `STOCK/`,
  the launcher starts the stock instrument too, without flashing, and can make it the default
  ([Keep the stock synth](./owners/keep-stock.md)). Going back for good is one SYSTEM UPDATE away
  ([Going back](./owners/going-back.md)).
- **For developers:** the whole machine in plain C: a 372 MHz floating-point DSP, 64 MB of RAM,
  a 240x320 screen, 37 keys and buttons, five encoders, stereo audio in and out, USB. Build on
  Linux, and run your app straight into the unit's memory over USB MIDI in a second or two
  ([Tutorial](./developers/tutorial.md)).

:::warning Unofficial
Hako is not by, affiliated with or supported by Sonicware, and contains nothing of Sonicware's
firmware. It is for the original ELZ_1 only, not the ELZ_1 *play* or *core*. You use it at your
own risk; it has been built so that the unit can always come back, and the boot menu, which Hako
never touches, can always put the stock firmware back.
:::

## How it fits together

1. **The loader** replaces the stock program in the flash. At power-on it starts `APP.BIN`
   from the unit's disk.
2. **The launcher** is that `APP.BIN`. It shows a menu of the apps on the disk (each in its own
   folder) and on a USB stick, starts the one you pick, and remembers it for next time.
3. **Apps** own the whole unit while they run. Three quick clicks of the power button go back to
   the launcher; an app that hangs comes back to it by itself.
4. **STOCK** is the app that starts Sonicware's own firmware from `STOCK/ELZ_1.BIN` on the disk:
   the stock instrument, unchanged, beside the platform.
