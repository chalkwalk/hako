<!-- SPDX-License-Identifier: MIT -->
# Third-party code and data

| What | Where | Licence | Source |
|---|---|---|---|
| TinyUSB 0.21.0, host side (core, hub, MSC, MIDI, the Mentor MUSB host driver) | `sdk/ext/tinyusb/` | MIT (`LICENSES/TinyUSB-MIT.txt`) | github.com/hathach/tinyusb |
| FatFs R0.16 | `sdk/ext/fatfs/` | FatFs licence, 1-clause BSD style (`LICENSES/FatFs.txt`) | elm-chan.org/fsw/ff |
| X11 misc-fixed 6x13, converted by `tools/fontfixed.py` | `sdk/font15.h` | public domain | the X.Org fonts |
| GCC 15.2 and binutils 2.45, built by `toolchain/build-gcc-tic6x.sh` (not in the repository) | `third_party/tic6x/` | GPL-3.0 with the GCC runtime library exception | gnu.org |

What changed in the vendored code, and why: [sdk/ext/README.md](sdk/ext/README.md). The compiler's
patches are `toolchain/gcc-c6x-dp2-cost.patch`, `toolchain/gcc-c6x-sched.patch` and
`toolchain/gcc-sms.patch` (GPL-3.0, as GCC). An app built with them links only
GCC's runtime (under the runtime library exception) and the code above: no GPL code runs on the
unit.

The hardware facts in `sdk/` come from TI's documents for the TMS320C6748 (the technical reference
manual and the data sheet), TI's StarterWare (BSD), and measurement on the unit.
