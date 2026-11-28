<!-- SPDX-License-Identifier: MIT -->
# AGENTS.md: Hako orientation

`CLAUDE.md` and `GEMINI.md` are symlinks to this file. If this checkout is in the shared
workspace (`/home/programming/`), its `AGENTS.md` comes first.

Hako is a firmware platform for the Sonicware ELZ_1 (TI TMS320C6748 DSP, 64 MB DDR2, a 240x320
screen, 37 keys and buttons, five encoders, USB): a loader flashed once, a launcher, an SDK in
C99, example apps, and `hako`, the computer's side. Read [README.md](README.md) first.

## The documents, in order for new work

**PRINCIPLES -> GOALS -> DESIGN -> ROADMAP -> HANDOFF.** `HANDOFF.md` says where things stand;
rewrite its State and Next when you stop. Each folder's README covers that part.

## Ground rules

- The unit is real hardware with someone's headphones on it. Run builds from RAM
  (`hako run`) first; install after. Flash nothing (`make image`, SYSTEM UPDATE) without the
  owner. Keep sounds short and moderate. Record only the audio inputs the unit is wired to
  (`--use`), never microphones; no cameras.
- A shared unit: set `HAKO_LOCK=/path/to/module.py:NAME` (a module with `claim(name, wait=)`
  and `touch(name)`) and every `hako` command takes turns through it. The audio interface for
  `listen`, `film` and `play`: `HAKO_AUDIO` and `HAKO_AUDIO_CHANNELS`. In the shared workspace
  its `AGENTS.md` gives the values (the device `elz1`).
- The unit's state (which loader and launcher it runs, what is on its disk, its default app)
  is in `HANDOFF.md`; update it when you change any of them. An owner unit may boot to the
  stock firmware through STOCK: hold MENU at power-on for the launcher's menu.
- `export TMPDIR=$PWD/work/tmp` before builds and tests on a shared machine.
- Host tests: `make test`, last line `ALL PASS`. On the unit: `hako test tests/unit/*.py`,
  last line `ALL PASS`.
- Builds `-j4` on a shared machine. `work/` and `third_party/` are not tracked.
- Code: C99 for everything on the unit, one file per app is fine, no heap. Comments say why, in
  short plain sentences. An SPDX line in every file.
- Nothing of Sonicware's: no bytes, addresses or artwork of the stock firmware, no
  reverse-engineering notes (GOALS A1). STOCK's few facts about how the stock firmware starts
  come from watching it start on the unit (`stock/README.md`); its official files are known by
  SHA-256 only. A hardware fact cites TI's documents, StarterWare, or a measurement on the unit.
- MIT for our code; vendored code keeps its licence and is listed in THIRDPARTY.md.
