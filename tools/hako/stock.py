# SPDX-License-Identifier: MIT
"""Your own copy of Sonicware's firmware onto the unit, for the launcher's STOCK app to start.

    hako stock FILE           FILE: the zip from Sonicware's website, or the ELZ_1.bin in it
    hako stock FILE --check   only say whether STOCK can start it

It checks the file as STOCK (stock/main.c) does: an update file whose SYSTEM part is whole, its
sections below the apps' memory. Then it writes it to the unit's disk as STOCK/ELZ_1.BIN over
USB MIDI (about a minute; copying it there by hand while the launcher's menu shows does the
same). STOCK.APP comes with Hako's disk. Then choose STOCK in the menu; it becomes the default,
so the unit starts the stock instrument at power-on, and MENU held at power-on gives the menu.

Nothing is flashed, and nothing of Sonicware's is in Hako: the file is your own download.
"""
import argparse
import io
import struct
import zipfile
import zlib

TOP, BOTTOM = 0xC1800000, 0xC0000000        # stock/main.c's STOCK_TOP, STOCK_BOTTOM
MAX = 6 << 20


def _crc(block, at):
    return zlib.crc32(block[:at] + b"\0\0\0\0" + block[at + 4:]) & 0xFFFFFFFF


def firmware(data):
    """(major, minor, build) of an update file STOCK can start; SystemExit saying why not."""
    if len(data) < 64 or len(data) > MAX or data[:4] != b"cmtd" or struct.unpack_from("<I", data, 4)[0] != 1:
        raise SystemExit("not an ELZ_1 firmware file")
    if _crc(data, 12) != struct.unpack_from("<I", data, 12)[0]:
        raise SystemExit("the firmware file is damaged (CRC)")
    off = size = 0
    for i in range(struct.unpack_from("<I", data, 16)[0]):
        if 20 + 24 * (i + 1) > len(data):
            break
        t, _, _, _, o, s = struct.unpack_from("<6I", data, 20 + 24 * i)
        if t == 3:
            off, size = o, s
    m = data[off:off + size]
    if not size or len(m) != size or size < 0x24 or m[:4] != b"mmtd":
        raise SystemExit("the firmware file has no SYSTEM part")
    major, minor, build, msize, crc, entry, n = struct.unpack_from("<7I", m, 4)
    if msize != size or _crc(m, 0x14) != crc:
        raise SystemExit("the firmware's SYSTEM part is damaged")
    p, entry_in = 0x24, False
    if not 0 < n <= 64:
        raise SystemExit("the firmware's sections are out of place")
    for _ in range(n):
        if p + 12 > size or m[p:p + 4] != b"sect":
            raise SystemExit("the firmware's sections are out of place")
        addr, length = struct.unpack_from("<II", m, p + 4)
        if length > size - p - 12 or addr < BOTTOM or addr > TOP or length > TOP - addr:
            raise SystemExit("the firmware's sections are out of place")
        entry_in |= addr <= entry < addr + length
        p += 12 + length
    if not entry_in or p != size:
        raise SystemExit("the firmware's sections are out of place")
    return major, minor, build


def read(path):
    """The update file's bytes, from Sonicware's zip or the file itself."""
    raw = open(path, "rb").read()
    if raw[:2] != b"PK":
        return raw
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        names = [n for n in z.namelist() if n.upper().endswith("ELZ_1.BIN") and "__MACOSX" not in n]
        if len(names) != 1:
            raise SystemExit("%s: no single ELZ_1.bin inside" % path)
        return z.read(names[0])


def main(argv=None):
    ap = argparse.ArgumentParser(prog="hako stock", description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("file", help="Sonicware's zip, or the ELZ_1.bin in it")
    ap.add_argument("--check", action="store_true", help="only check it")
    ap.add_argument("--dev", help="raw MIDI device, e.g. /dev/snd/midiC3D0")
    a = ap.parse_args(argv)
    data = read(a.file)
    v = firmware(data)
    print("Sonicware firmware v%d.%d (build %d): STOCK can start it" % v)
    if a.check:
        return 0
    from . import unit
    unit.send(unit.launcher(a.dev), data, "STOCK/ELZ_1.BIN")
    print("now choose STOCK in the launcher's menu")
    return 0
