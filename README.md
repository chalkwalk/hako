<!-- SPDX-License-Identifier: MIT -->
# Hako

**A firmware platform for the Sonicware ELZ_1**: a loader you flash once with the unit's own
SYSTEM UPDATE, a launcher that starts apps from its disk, a USB stick or straight from your
computer, and an SDK to write those apps in plain C. With your own copy of Sonicware's firmware
on the disk, the launcher starts the stock instrument too, without flashing.

> Unofficial. Hako is not by, affiliated with or supported by Sonicware. It is for the original
> ELZ_1 only (not the ELZ_1 *play* or *core*). It contains nothing of Sonicware's firmware, and
> you can always go back to it.

<p align="center">
  <img src="website/static/img/screens/splash.png" width="240" alt="Hako starting on the ELZ_1">
  <img src="website/static/img/screens/launcher.png" width="240" alt="The launcher's menu: Shuttle the default, STOCK, and an app on a USB stick">
</p>

The documentation, with the install guide and the tutorial, is at
**[hako.chalkwalkmusic.com](https://hako.chalkwalkmusic.com)**.

## What is here

| | |
|---|---|
| [`loader/`](loader/README.md) | the program flashed in place of the stock one: starts `APP.BIN` from the disk |
| [`launcher/`](launcher/README.md) | the menu of apps; runs apps sent over USB MIDI |
| [`stock/`](stock/README.md) | STOCK: starts the owner's own copy of Sonicware's firmware from the disk |
| [`sdk/`](sdk/README.md) | the headers an app is written with: screen, controls, audio, USB, disk |
| [`examples/`](examples/README.md) | six apps, each adding one thing: the tutorial's code |
| [`tools/`](tools/hako/cli.py) | `hako`: build, run, install, drive and test apps from a Linux computer |
| [`toolchain/`](toolchain/build-gcc-tic6x.sh) | builds the compiler: GCC 15 for the C6000 with one patch |
| `tests/` | `host/` on the computer, `unit/` on the unit |
| `website/` | the documentation site (Docusaurus) |

## Quick start (developers)

    toolchain/build-gcc-tic6x.sh            # once: the compiler into third_party/tic6x (an hour)
    make                                    # the launcher and the examples
    make test                               # the host tests: ALL PASS
    tools/bin/hako run work/apps/hello/APP.BIN

The unit needs the loader flashed once (`make image`, then
[loader/README.md](loader/README.md)) and the launcher on its disk (`make disk`).
`hako` needs Python 3 with numpy, and ALSA (`arecord`, `aplay`); `film` needs ffmpeg.

## Status

Version 0.2.0, before its first release. Everything here runs on the developer's unit; the
loader built by GCC has yet to be flashed there (the unit runs its predecessor, built by TI's
compiler). [ROADMAP.md](ROADMAP.md) has what comes before a release.

## History

The commit history was written for this public repository: a dozen commits, each a layer of the
code as it is now, dated when that layer was first built (October and November 2026). The work
behind it, with its reverse engineering of the hardware, stays private.

## Licence

MIT ([LICENSE](LICENSE)), except the vendored code under `sdk/ext/`, which keeps its own
([THIRDPARTY.md](THIRDPARTY.md)). The ELZ_1 and Sonicware are Sonicware's trademarks.
