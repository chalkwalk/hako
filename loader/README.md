<!-- SPDX-License-Identifier: MIT -->
# The loader

Flashed once, with the unit's own SYSTEM UPDATE, in place of the stock program. At power-on it
reads `APP.BIN` from the root of the unit's disk into DDR, checks it and starts it. With Hako's
disk, `APP.BIN` is the [launcher](../launcher/README.md), which then starts the apps.

    make image          # work/image/ELZ_1.BIN, version 0.2.0

## Flashing it

1. Copy `work/image/ELZ_1.BIN` to the root of the unit's disk (boot menu: hold OSCILLATOR at
   power-on, **USB MSC**, copy, eject).
2. Boot menu, **SYSTEM UPDATE**. The unit flashes it and restarts.
3. It shows `Hako loader 0.2.0`, the size, load address and entry of `APP.BIN`, the read time and
   the CRC, then `starting`, and the app takes over the screen.

Messages in red stop it there: no `APP.BIN`, not an `APP.BIN`, a bad address, size or entry, a
read error, or a CRC mismatch. The power button still switches off.

Going back to the stock firmware is the same with Sonicware's own `ELZ_1.BIN` (see
[docs/STOCK.TXT](../docs/STOCK.TXT)). The boot menu, BOOT and the presets are never touched.

## How it works

- `APP.BIN` (`hako pack`, the format in `tools/hako/appfile.py`): a 32-byte header (`eapp`,
  format 1, load address, size, entry, CRC-32) and the app's memory image from its lowest to its
  highest address, `.bss` included as zeros. Apps are linked with `sdk/gcc/app.ld` at
  **0xC1800000**, above the loader itself (0xC141B480).
- The loader mounts the disk with `sdk/fat.h` (read only), reads the file straight to its load
  address, checks the CRC, writes back and invalidates the caches (L1D, L2, L1P) and calls the
  entry, `_c_int00`, which sets up its own stack and data.
- The update file (`hako image`) holds the loader alone: a `cmtd` container with one SYSTEM
  entry, whose `mmtd` image is the loader's segments and its entry point.
- At about 1 MB/s a 100 KB app loads in about 0.1 s.
