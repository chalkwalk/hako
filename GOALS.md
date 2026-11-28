<!-- SPDX-License-Identifier: MIT -->
# Goals

> **Draft (2026-11-28)**, from the owner's decisions of that day; G1-G4, N1-N3 and A1-A3 are as
> agreed, the wording is the builder's.

**For whom:** ELZ_1 owners who want to try apps, and developers who want to write one. For the
original ELZ_1 only; it might port to the ELZ_1 *play* or *core* or the SmplTrek (the same DSP),
but has never been tried on them.

## Goals

- **G1** An owner installs it from the release zip with the unit's own SYSTEM UPDATE, and can
  always go back.
- **G2** A developer goes from a checkout to their own app running from RAM in one sitting, by
  the tutorial.
- **G3** The unit can still boot the stock instrument: the owner puts their own copy of
  Sonicware's firmware file in `STOCK/` on the disk, and the launcher's STOCK app starts it.
- **G4** Everything shipped is built by GCC from this repository.

## Non-goals

- **N1** Instruments: the rack and its modules (and their module format) are a separate project
  built on Hako.
- **N2** Windows or macOS command-line tools: the browser sender (`tools/web/sendapp.html`)
  runs and installs apps from any computer with Chrome.
- **N3** A host emulator for apps (perhaps later).

## Anti-goals

- **A1** Any byte, address or artwork of Sonicware's firmware, in files or in history;
  reverse-engineering notes.
- **A2** Anything that patches the stock image.
- **A3** A name, logo or wording that could pass for Sonicware's.

## The first release

The platform zip (the loader's `ELZ_1.BIN`, the launcher, the examples, `STOCK/README.TXT`,
install notes, checksums, licences) and the SDK, once the GCC loader has been flashed on the
developer's unit and someone else has followed the install page.
