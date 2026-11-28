<!-- SPDX-License-Identifier: MIT -->
# Handoff

## State (2026-11-28)

Hako 0.2.0 built from the ELZ_1 platform work: loader, launcher, SDK, six examples, `hako`, host
and unit tests, the documentation site. All builds with GCC 15.2 (the dp2 patch); `make test`
says ALL PASS; `hako test tests/unit/*.py` passed on the developer's unit (each example RAM-run).
On the developer's unit (2026-11-28) the disk was cleared and filled as the install page says,
with STOCK and the owner's v7 file in `STOCK/`; launcher 7 runs there under the earlier loader
(0.1.3), not yet the GCC loader. STOCK passed: the stock firmware starts from the launcher and
plays, with no button held; it switches off normally; as the default it starts at power-on, and
MENU held gives the menu. Not seen: the stock firmware on USB. The repository is private on
GitHub; `main` pushed once (CI's build passed; Pages waits for the repository to be public).

## Next

See ROADMAP.md, "Before the first release". The first step needs the owner at the unit: flash
`work/image/ELZ_1.BIN`, check the launcher and STOCK start under it, flash the stock file back and
forth once.
