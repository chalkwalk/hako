# SPDX-License-Identifier: MIT
"""APP.BIN: an app linked as one contiguous block (sdk/gcc/app.ld), as the loader and the
launcher load it. A 32-byte header, then the block with .bss and the gaps stored as zeros:

    +0x00 'eapp'   +0x04 format (1)   +0x08 load address   +0x0c size
    +0x10 entry    +0x14 CRC-32 of the block (zlib)          +0x18 8 bytes 0

Format 2 (`hako pack --lz4`) keeps the header but stores the block as LZ4, its length at +0x18:
for the unit's disk, where the launcher unpacks it. The flashed loader reads format 1 only, so
the launcher itself (APP.BIN) stays format 1.

    hako pack APP.out APP.BIN               an ELF as APP.BIN
    hako pack --lz4 APP.BIN|APP.out NAME.APP
    hako pack --unpack NAME.APP APP.BIN     back to format 1
"""
import argparse
import struct
import zlib

from . import lz4

LOW, HIGH = 0xC1800000, 0xC4000000          # where the loader and the launcher accept an app
LOADER_LOW, LOADER_HIGH = 0xC141B480, 0xC151B480   # the loader itself (`hako image`)


def elf_segments(path, fill=True):
    """(entry, [{addr, data}]): an ELF32 little-endian file's PT_LOAD segments, each zero-filled
    up to its memory size (nothing clears DDR at boot, so an app's .bss is stored as zeros);
    fill=False: the file's bytes only (the loader clears its own .bss)."""
    b = open(path, "rb").read()
    if b[:4] != b"\x7fELF" or b[4] != 1 or b[5] != 1:
        raise SystemExit("%s: not a 32-bit little-endian ELF" % path)
    entry, phoff = struct.unpack_from("<II", b, 24)
    phentsize, phnum = struct.unpack_from("<HH", b, 42)
    segs = []
    for i in range(phnum):
        typ, off, vaddr, paddr, filesz, memsz = struct.unpack_from("<6I", b, phoff + i * phentsize)
        if typ == 1 and (memsz if fill else filesz):
            segs.append(dict(addr=paddr, data=b[off:off + filesz] + b"\0" * ((memsz - filesz) if fill else 0)))
    return entry, segs


def app_bin(elf, low=LOW, high=HIGH):
    """An ELF as APP.BIN (format 1) bytes."""
    entry, segs = elf_segments(elf)
    lo = min(s["addr"] for s in segs)
    hi = max(s["addr"] + len(s["data"]) for s in segs)
    if lo < low or hi > high:
        raise SystemExit("%s: 0x%08x-0x%08x is outside 0x%08x-0x%08x" % (elf, lo, hi, low, high))
    block = bytearray(hi - lo)
    for s in segs:
        block[s["addr"] - lo:s["addr"] - lo + len(s["data"])] = s["data"]
    if not lo <= entry < hi:
        raise SystemExit("entry 0x%08x outside the image" % entry)
    crc = zlib.crc32(block) & 0xFFFFFFFF
    return struct.pack("<4s5I8x", b"eapp", 1, lo, len(block), entry, crc) + bytes(block)


def main(argv=None):
    ap = argparse.ArgumentParser(prog="hako pack", description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("src", help="an app's ELF (app.out) or an APP.BIN")
    ap.add_argument("out")
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--lz4", action="store_true", help="format 2, for the unit's disk")
    g.add_argument("--unpack", action="store_true", help="format 2 back to format 1")
    a = ap.parse_args(argv)
    raw = open(a.src, "rb").read()
    if raw[:4] == b"\x7fELF":
        raw = app_bin(a.src)
    elif raw[:4] != b"eapp":
        raise SystemExit("%s: neither an ELF nor an APP.BIN" % a.src)
    if a.lz4:
        out = lz4.pack_app(lz4.unpack_app(raw))
    elif a.unpack:
        out = lz4.unpack_app(raw)
    else:
        out = lz4.unpack_app(raw)
    open(a.out, "wb").write(out)
    _, fmt, lo, size, entry, crc = struct.unpack_from("<4s5I", out)
    print("wrote %s: format %d, 0x%08x, %d bytes (%d on the disk), entry 0x%08x, crc %08x"
          % (a.out, fmt, lo, size, len(out), entry, crc))
    return 0
