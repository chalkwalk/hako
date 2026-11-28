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

## Next

See ROADMAP.md, "Before the first release". The first step needs the owner at the unit: someone
other than the developer follows the install page.
