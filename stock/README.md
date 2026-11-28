<!-- SPDX-License-Identifier: MIT -->
# STOCK

Starts the owner's own copy of Sonicware's firmware, `STOCK/ELZ_1.BIN` beside `STOCK/STOCK.APP`,
without flashing. The launcher lists it like any app; chosen once, it is the default, so the unit
starts the stock instrument at power-on and MENU held at power-on gives the menu.

`main.c` reads and checks the file (the container's and the SYSTEM part's CRCs, every section below
the apps' memory, the entry inside one), stops what the launcher and it left running, copies the
sections into place and jumps. What the stock firmware needed that a power-on gives it, found on the
unit (2026-11-28):

- **The power line.** Its start-up drops GP4[12] for a while, counting on the power button still
  being held. `keeper.S`, loaded onto PRU0 just before the jump, sets the line again every 11 µs for
  about 6 s and halts. `keeper.h` holds it assembled; the build doesn't need a PRU assembler. To change
  it, build binutils with `--target=pru` (only `as`, `ld`, `objcopy`) and follow the commands at the
  top of `keeper.S`.
- **The panel's window.** It only writes pixels, into whatever window was left: set full-screen.
- **The controllers.** The LCD controller, USB0 and McASP0 go through a PSC reset.

It must start from the disk, not with `hako run`: a RAM-run starts the watchdog, which can't be
stopped and which the stock firmware doesn't kick. `hako stock FILE` checks a file the same way
(`tools/hako/stock.py`, tested in `tests/host/stock.py`), says by SHA-256 whether it is one of
Sonicware's official files, and installs it; `hako stock` alone moves the `ELZ_1.bin` a Sonicware
update left in the disk's root into `STOCK/`. The sections must end below the loader's address
(0xC141B480): every release v2-v7 does, and a loader image doesn't, so STOCK never starts a loader
and the launcher again in a loop. Tested with v7.0; it says so on screen for any other version.
