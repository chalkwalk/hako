<!-- SPDX-License-Identifier: MIT -->
# Handoff

## State (2026-11-28)

Hako 0.2.0 built from the ELZ_1 platform work: loader, launcher, SDK, six examples, `hako`, host
and unit tests, the documentation site. All builds with GCC 15.2 (the dp2 patch); `make test`
says ALL PASS; `hako test tests/unit/*.py` passed on the developer's unit, under launcher 7 and loader 0.2.0 too (each example RAM-run; HELLO from the disk).
On the developer's unit (2026-11-28) the disk was cleared and filled as the install page says,
with STOCK and the owner's v7 file in `STOCK/`; the owner then flashed the GCC loader 0.2.0 with
SYSTEM UPDATE. STOCK passed under both loaders: the stock firmware starts from the launcher and
plays, with no button held; it switches off normally; as the default it starts at power-on, and
MENU held gives the menu; its USB MIDI enumerates once set to device in its own settings. Then the round
trip with the scripts: `hako uninstall` and SYSTEM UPDATE gave plain stock; `hako setup` (which
moved Sonicware's v7.0 from the root into STOCK/) and SYSTEM UPDATE gave Hako again, booting to
stock through STOCK. The boot menu's USB MSC shows as `usb-SNCWR_ELZ_1_00000000` (it can't be
ejected; unmounting is enough); setup found it by its contents. The repository is public
since 2026-11-28 evening, and the site is live at https://hako.chalkwalkmusic.com (Pages from
`deploy.yml`, HTTPS enforced). The wiki is filled from `website/docs` by `wiki-sync.yml` on each push.

## The compiler's second patch (2026-11-30, in the shared toolchain)

`toolchain/gcc-c6x-sched.patch`, applied by `build-gcc-tic6x.sh` after the dp2 patch: the schedulers
before register allocation get real latencies (they saw zero; `-mpre-latency`, on by default), and
`-msms` pipelines loops with GCC's swing modulo scheduler, splitting each loop's values between the A
and B sides. On Shuttle's modules (cycles a block, bit-identical output, the table at the patch's
head) fm2 -34 %, fm -21 %, surf -59 % with `-msms`; acid and chorus build with `-mno-pre-latency`.
The shared toolchain (/home/programming/elz_1/third_party/tic6x, which third_party/tic6x links to)
was rebuilt with it by the script on 2026-11-30 (`--version`: "GCC, hako: dp2 sched"); the dp2-only
one is beside it as tic6x-dp2. With it: `make test` ALL PASS here; Shuttle's host tests ALL PASS
and its unit suite 22 of 23 (over_budget's scene fits now that the modules are faster). Hako's own
unit tests have not been run with it yet, and the launcher and loader on the unit are the old
compiler's (rebuilt only when next installed).

## STOCK after an app (2026-11-29, on main)

The owner found STOCK hanging after Shuttle -> launcher (its "starting" line, the power button dead;
a battery pulled), and switching off 8 s in after a RAM-run. Two causes, both fixed in stock/main.c
and passed at the unit by the owner (Shuttle, the launcher, STOCK: stock starts):
- An app with sound leaves the codec's side running (sdk/audio_hw.h: I2C0 out of reset, McASP0 and
  I2C0 on their pins, GP8[15] an output, EDMA events pending). Found by a register snapshot over the
  lab from a power-on and after Shuttle; those go back as at power-on before the jump, McASP0 off.
- A RAM-run leaves the watchdog on until a reset, and stock never kicks it: STOCK now refuses
  ("an app came from the computer: switch off and on, then STOCK").
STOCK.APP of f8b7827 is installed on the developer's unit.

## Next

See ROADMAP.md, "Before the first release". The first step needs the owner at the unit: someone
other than the developer follows the install page.
