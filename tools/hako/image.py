# SPDX-License-Identifier: MIT
"""The update file the unit's boot menu flashes with SYSTEM UPDATE (ELZ_1.BIN), holding one
program: the loader (loader/). Only the writer is here: a container with one SYSTEM entry,
whose image is the ELF's loadable segments and its entry point, as the bootloader copies them
to memory and jumps. Every field is little-endian; every CRC is zlib's CRC-32 of the whole block
with its own CRC field as zero.

    container  'cmtd' format(1) 0 crc count(1), then per entry:
               type(3: SYSTEM) major minor build offset size
    image      'mmtd' major minor build size crc entry count 0xFFFFFFFF,
               then count x ('sect' load-address size data) back to back

    hako image loader.out ELZ_1.BIN [--version 0.2.0]
"""
import argparse
import struct
import zlib

from . import appfile


def build_image(major, minor, build, entry, sects):
    out = bytearray(36)
    for addr, data in sects:
        out += b"sect" + struct.pack("<2I", addr, len(data)) + data
    struct.pack_into("<4s8I", out, 0, b"mmtd", major, minor, build, len(out), 0, entry, len(sects), 0xFFFFFFFF)
    struct.pack_into("<I", out, 20, zlib.crc32(out) & 0xFFFFFFFF)
    return bytes(out)


def build_container(entries):
    """entries: [(type, major, minor, build, blob)]"""
    out = bytearray(20 + 24 * len(entries))
    for i, (typ, major, minor, build, blob) in enumerate(entries):
        struct.pack_into("<6I", out, 20 + 24 * i, typ, major, minor, build, len(out), len(blob))
        out += blob
    struct.pack_into("<4s4I", out, 0, b"cmtd", 1, 0, 0, len(entries))
    struct.pack_into("<I", out, 12, zlib.crc32(out) & 0xFFFFFFFF)
    return bytes(out)


def check(data):
    """The file's own CRCs and layout, as written: raises ValueError if anything is off."""
    def crc0(b, off):
        b = bytearray(b)
        b[off:off + 4] = b"\0\0\0\0"
        return zlib.crc32(b) & 0xFFFFFFFF
    magic, fmt, _, crc, n = struct.unpack_from("<4s4I", data)
    if magic != b"cmtd" or crc != crc0(data, 12):
        raise ValueError("container: bad magic or CRC")
    for i in range(n):
        typ, _, _, _, off, size = struct.unpack_from("<6I", data, 20 + 24 * i)
        blob = data[off:off + size]
        if blob[:4] != b"mmtd" or struct.unpack_from("<I", blob, 20)[0] != crc0(blob, 20):
            raise ValueError("image %d: bad magic or CRC" % i)


def main(argv=None):
    ap = argparse.ArgumentParser(prog="hako image", description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("elf")
    ap.add_argument("out")
    ap.add_argument("--version", default="0.0.0", help="MAJOR.MINOR.BUILD, shown by the boot menu")
    a = ap.parse_args(argv)
    major, minor, build = (int(x) for x in a.version.split("."))
    entry, segs = appfile.elf_segments(a.elf, fill=False)
    for s in segs:
        if not (appfile.LOADER_LOW <= s["addr"] and s["addr"] + len(s["data"]) <= appfile.LOADER_HIGH):
            raise SystemExit("%s: a segment at 0x%08x is outside the loader's room" % (a.elf, s["addr"]))
    img = build_image(major, minor, build, entry, [(s["addr"], s["data"]) for s in segs])
    data = build_container([(3, major, minor, build, img)])
    check(data)
    open(a.out, "wb").write(data)
    print("wrote %s: version %s, entry 0x%08x, %d sections, %d bytes" % (a.out, a.version, entry, len(segs), len(data)))
    return 0
