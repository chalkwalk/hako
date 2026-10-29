# SPDX-License-Identifier: MIT
"""An app calls nothing outside itself. Below the loader (0xC1000000-0xC141B47F) the DDR holds
whatever the flashed image's other sections put there; with Hako's image alone, nothing: noise.
Code that branches there, or loads and stores through an address there, hangs the unit with a
black screen and a dead power button (it happened once, with an app built against a firmware
that had something there).

For each C6000 ELF (an app's app.out, the loader's) this reports:
  code   a value in that range built by mvk(l) + mvkh and then branched to or used as a
         load/store base, or a direct branch there: FAILS. (Floats from -8.0 to -12.1 have
         the same bits, e.g. -10.0 = 0xC1200000; they go to arithmetic, not to a branch.)
  data   a 32-bit word with a value in that range in an allocated non-code section: listed
         with -v only (most are floats).

    hako check [-q | -v] ELF...       exit status 1 if any ELF has such code
"""
import os
import re
import struct
import subprocess
import sys

LO, HI = 0xC1000000, 0xC141B480
HAKO_GCC = os.environ.get("HAKO_GCC", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "third_party", "tic6x"))
OBJDUMP = os.path.join(HAKO_GCC, "bin", "tic6x-elf-objdump")
READELF = os.path.join(HAKO_GCC, "bin", "tic6x-elf-readelf")
MV = re.compile(r'\b(mvk|mvkl|mvkh|mvklh)\s+\.\S+\s+(-?\d+|0x[0-9a-f]+),\s*(\w+)')
BR = re.compile(r'\b(?:b|bnop|callp)\s+\.\S+\s+([0-9a-f]{8})\b')
FN = re.compile(r'^[0-9a-f]+ <(.+)>:$')
LOOK = 24                                   # instructions after an mvkh to look for its use


def used_as_address(lines, reg):
    """1 if a following instruction branches to reg or uses it as a load/store base."""
    br = re.compile(r'\bb(?:nop)?\s+\.S\d\s+%s\b' % reg)
    base = re.compile(r'\*(?:\+\+|--|\+|-)?%s\b' % reg)
    return int(any(br.search(line) or base.search(line) for line in lines))


def code_refs(elf):
    out = subprocess.run([OBJDUMP, '-d', elf], capture_output=True, text=True, check=True).stdout
    lines = out.splitlines()
    low, fn, hits = {}, '?', []
    for i, line in enumerate(lines):
        m = FN.match(line)
        if m:
            fn, low = m.group(1), {}
            continue
        m = MV.search(line)
        if m:
            op, v, reg = m.group(1), int(m.group(2), 0) & 0xFFFFFFFF, m.group(3)
            if op in ('mvk', 'mvkl'):
                low[reg] = v & 0xFFFF
            elif op == 'mvkh':
                full = (v & 0xFFFF0000) | low.get(reg, 0)
                if LO <= full < HI and used_as_address(lines[i + 1:i + 1 + LOOK], reg):
                    hits.append((full, fn))
            continue
        m = BR.search(line)
        if m and LO <= int(m.group(1), 16) < HI:
            hits.append((int(m.group(1), 16), fn))
    return hits


def data_refs(elf):
    sec = subprocess.run([READELF, '-S', '-W', elf], capture_output=True, text=True, check=True).stdout
    raw = open(elf, 'rb').read()
    hits = []
    for m in re.finditer(r'\]\s+(\S+)\s+PROGBITS\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+\S+\s+(\S*)', sec):
        name, addr, off, size, flags = (m.group(1), int(m.group(2), 16), int(m.group(3), 16),
                                        int(m.group(4), 16), m.group(5))
        if 'A' not in flags or 'X' in flags:
            continue
        for i in range(0, size - 3, 4):
            w = struct.unpack_from('<I', raw, off + i)[0]
            if LO <= w < HI:
                hits.append((w, '%s+%#x' % (name, addr + i)))
    return hits


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    verbose, quiet = '-v' in argv, '-q' in argv
    elfs = [a for a in argv if a not in ('-v', '-q')]
    if not elfs:
        print(__doc__.strip())
        return 2
    if not os.path.exists(OBJDUMP):
        raise SystemExit("no %s: toolchain/build-gcc-tic6x.sh (or HAKO_GCC)" % OBJDUMP)
    bad = 0
    for elf in elfs:
        code = sorted(set(code_refs(elf)))
        bad += bool(code)
        if quiet and not code:
            continue
        print('%-5s %s' % ('FAIL' if code else 'ok', elf))
        for v, where in code:
            print('      code %#010x in %s' % (v, where))
        if verbose:
            for v, where in data_refs(elf):
                f = struct.unpack('<f', struct.pack('<I', v))[0]
                print('      data %#010x (%g as a float) at %s' % (v, f, where))
    print('%d of %d call outside themselves' % (bad, len(elfs)))
    return 1 if bad else 0
