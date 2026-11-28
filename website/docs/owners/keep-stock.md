---
sidebar_position: 3
slug: /keep-stock
title: Keep the stock synth
---

<!-- SPDX-License-Identifier: MIT -->

Hako can start Sonicware's own firmware from the disk, so the unit stays the synth it was and
gains the platform beside it. Nothing more is flashed.

1. You need Sonicware's `ELZ_1.bin` in the `STOCK/` folder on the unit's disk. If you moved it
   there when you [installed Hako](./install.md), that's done. Otherwise download the firmware from Sonicware's website (a zip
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
