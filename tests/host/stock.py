# SPDX-License-Identifier: MIT
"""`hako stock`'s check of a firmware file, on made-up files (nothing of Sonicware's here): what
STOCK (stock/main.c) starts, and what it refuses."""
import io
import os
import struct
import sys
import zipfile
import zlib

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
try:
    from hako import stock  # noqa: E402
except ImportError:            # (not in this checkout)
    print("ok stock.py: not here")
    sys.exit(0)

bad = n = 0


def check(ok, what):
    global bad, n
    n += 1
    if not ok:
        bad += 1
        print("FAIL", what)


def crc_in(block, at):
    c = zlib.crc32(block[:at] + b"\0\0\0\0" + block[at + 4:]) & 0xFFFFFFFF
    return block[:at] + struct.pack("<I", c) + block[at + 4:]


def update(sections, entry, fix=True):
    """A cmtd file with one SYSTEM (mmtd) entry holding these (address, bytes) sections."""
    body = b"".join(b"sect" + struct.pack("<II", a, len(d)) + d for a, d in sections)
    m = b"mmtd" + struct.pack("<7I", 7, 0, 124, 0x24 + len(body), 0, entry, len(sections)) + struct.pack("<I", 0xFFFFFFFF) + body
    if fix:
        m = crc_in(m, 0x14)
    head = b"cmtd" + struct.pack("<4I", 1, 0, 0, 1) + struct.pack("<6I", 3, 7, 0, 124, 44, len(m))
    f = head + m
    return crc_in(f, 12) if fix else f


def refused(data):
    try:
        stock.firmware(data)
        return False
    except SystemExit:
        return True


good = update([(0xC10A1C00, b"\x01" * 64), (0xC139E000, b"\x02" * 32)], 0xC10A1C10)
check(stock.firmware(good) == (7, 0, 124), "a whole file is accepted, its version read")
check(refused(good[:-1]), "a short file is refused")
check(refused(good[:60] + bytes([good[60] ^ 1]) + good[61:]), "a flipped byte is refused (the file's CRC)")
check(refused(update([(0xC10A1C00, b"\x01" * 64)], 0xC10A1C10, fix=False)), "CRCs not filled in: refused")
check(refused(update([(0xC141B470, b"\x01" * 32)], 0xC141B470)), "a section reaching the loader's address is refused")
check(refused(update([(0xC141B480, b"\x01" * 4)], 0xC141B480)), "a loader image (Hako's, at 0xC141B480) is refused: no loop")
check(refused(update([(0xC1800000, b"\x01" * 4)], 0xC1800000)), "a section in the apps' memory is refused")
check(refused(update([(0x11800000, b"\x01" * 4)], 0x11800000)), "a section below DDR is refused")
check(refused(update([(0xC10A1C00, b"\x01" * 64)], 0xC0000000)), "an entry outside every section is refused")
check(refused(b"PK" + good), "not an update file: refused")
check(not refused(update([(0xC141B470, b"\x01" * 16)], 0xC141B470)), "a section ending exactly at the loader's address is fine")
check(stock.official(good) is None, "a made-up file isn't official")
check(stock.OFFICIAL.get("488279efdb1da33b3fd007222e1f1fe67d4060da42877c2dfe0c5f01d0435ec9") == stock.TESTED, "v7.0's hash is the tested one")

z = io.BytesIO()
with zipfile.ZipFile(z, "w") as zf:
    zf.writestr("ELZ_1 v7.0/ELZ_1.bin", good)
    zf.writestr("__MACOSX/ELZ_1 v7.0/._ELZ_1.bin", b"junk")
path = os.path.join(os.environ.get("TMPDIR", "/tmp"), "stock_test_%d.zip" % os.getpid())
open(path, "wb").write(z.getvalue())
check(stock.read(path) == good, "the ELZ_1.bin is taken out of Sonicware's zip (not the __MACOSX copy)")
os.remove(path)

print("%s stock.py: %d checks" % ("FAIL" if bad else "ok", n))
sys.exit(bad != 0)
