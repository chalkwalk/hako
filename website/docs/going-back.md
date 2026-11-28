---
sidebar_position: 3
title: Going back to stock
---

<!-- SPDX-License-Identifier: MIT -->

Hako never touches the unit's boot menu, so the stock firmware can always be put back:

1. Download the latest ELZ_1 firmware from Sonicware's website (the ELZ_1's support or download
   page): a file named `ELZ_1.BIN`.
2. Switch the unit on holding **OSCILLATOR**, choose **USB MSC**, and copy that file to the root
   of the disk, replacing Hako's `ELZ_1.BIN`. Eject.
3. Choose **SYSTEM UPDATE**. The unit flashes it and starts as it came from Sonicware.

The apps' folders stay on the disk, harmless; delete them if you like. To come back to Hako, do the same with Hako's `ELZ_1.BIN`.

## STOCK/

Your downloaded `ELZ_1.bin` in `STOCK/` on the disk lets the launcher's STOCK app start the stock
instrument without flashing ([Install](./install.md), step 3), and keeps the file at hand for
going back. Nothing of Sonicware's is in Hako: the folder is for your own download.

How STOCK does it: the update file isn't signed, encrypted or compressed. Its SYSTEM part is a
handful of sections, each with a load address, and an entry point. STOCK checks the file's CRCs,
copies the sections into memory as the bootloader would, and jumps. Three things differ from a
real power-on, and STOCK sees to each: the stock start-up briefly drops the power-hold line,
counting on the power button still being held (a tiny program on the chip's PRU, which the stock
firmware doesn't use, holds it for the first seconds); the stock firmware never sets the screen's
drawing window (STOCK leaves it full-screen); and it expects the screen, USB and audio
controllers as at power-on (STOCK resets them).
