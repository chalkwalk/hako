<!-- SPDX-License-Identifier: MIT -->
# Handoff

## State (2026-11-28)

Hako 0.2.0 built from the ELZ_1 platform work: loader, launcher, SDK, six examples, `hako`, host
and unit tests, the documentation site. All builds with GCC 15.2 (the dp2 patch); `make test`
says ALL PASS; `hako test tests/unit/*.py` passed on the developer's unit (each example RAM-run).
The unit itself still runs the earlier loader (0.1.3) and launcher; Hako's have not been flashed
or installed there. The repository is private on GitHub and not yet pushed.

## Next

See ROADMAP.md, "Before the first release". The first step needs the owner at the unit: flash
`work/image/ELZ_1.BIN`, check the launcher starts, flash the stock file back and forth once.
