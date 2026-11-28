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

Keep your downloaded copy in `STOCK/` on the disk, so it is always at hand. A later launcher may
start the stock instrument from there without flashing (planned, not yet built). Nothing of
Sonicware's is in Hako: the folder is for your own download.
