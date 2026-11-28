<!-- SPDX-License-Identifier: MIT -->
# Contributing

Thank you. Hako is small on purpose (PRINCIPLES.md); a change should keep it readable in an
evening.

- **Bugs:** say which unit (the original ELZ_1), what you ran (`hako hello` prints the build) and
  what you saw. A screenshot (`hako screen shot`) helps.
- **Changes:** one idea a pull request. `make test` must end in `ALL PASS`; a change to anything
  that runs on the unit says how it was tried there (`hako test tests/unit/*.py`, or by hand).
- **Style:** C99, the surrounding code's layout, comments that say why in short plain sentences,
  an SPDX line in every new file. No heap on the unit.
- **Clean room:** nothing from Sonicware's firmware: no bytes, addresses, disassembly or
  descriptions of its code, no artwork. Hardware facts come from TI's documents, StarterWare or
  measurement, and say which.
- **Licence:** contributions are MIT, as the rest.
