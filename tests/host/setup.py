# SPDX-License-Identifier: MIT
"""`hako setup` and `hako uninstall` on a made-up disk (a folder): Sonicware's file kept in STOCK/,
an old loader of ours replaced, anything else left alone or refused, and the way back."""
import hashlib
import os
import shutil
import struct
import sys
import tempfile
import zlib

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
try:
    from hako import setup, stock  # noqa: E402
except ImportError:            # (not in this checkout)
    print("ok setup.py: not here")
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


def update(addr, fill, major=7):
    body = b"sect" + struct.pack("<II", addr, 64) + bytes([fill]) * 64
    m = b"mmtd" + struct.pack("<7I", major, 0, 1, 0x24 + len(body), 0, addr, 1) + struct.pack("<I", 0xFFFFFFFF) + body
    m = crc_in(m, 0x14)
    head = b"cmtd" + struct.pack("<4I", 1, 0, 0, 1) + struct.pack("<6I", 3, major, 0, 1, 44, len(m))
    return crc_in(head + m, 12)


SONIC7, SONIC6 = update(0xC10A1C00, 7), update(0xC10A1C00, 6, major=6)
stock.OFFICIAL[hashlib.sha256(SONIC7).hexdigest()] = "7.0"     # stand-ins for Sonicware's files
stock.OFFICIAL[hashlib.sha256(SONIC6).hexdigest()] = "6.0"
HAKO_OLD, HAKO_NEW = update(0xC141B480, 1), update(0xC141B480, 2)

tmp = tempfile.mkdtemp(dir=os.environ.get("TMPDIR"))
src = os.path.join(tmp, "release")
os.makedirs(os.path.join(src, "disk", "HELLO"))
os.makedirs(os.path.join(src, "disk", "STOCK"))
open(os.path.join(src, "ELZ_1.BIN"), "wb").write(HAKO_NEW)
open(os.path.join(src, "disk", "APP.BIN"), "wb").write(b"launcher")
open(os.path.join(src, "disk", "HELLO", "HELLO.APP"), "wb").write(b"hello")
open(os.path.join(src, "disk", "STOCK", "STOCK.APP"), "wb").write(b"stock")


def disk(files):
    d = tempfile.mkdtemp(dir=tmp)
    for name, data in files.items():
        os.makedirs(os.path.dirname(os.path.join(d, name)), exist_ok=True)
        open(os.path.join(d, name), "wb").write(data)
    return d


def read(d, name):
    p = os.path.join(d, name)
    return open(p, "rb").read() if os.path.exists(p) else None


def quiet(f, *a):
    so = sys.stdout
    sys.stdout = open(os.devnull, "w")
    try:
        f(*a)
        return True
    except SystemExit:
        return False
    finally:
        sys.stdout = so


d = disk({"ELZ_1.bin": SONIC7, "MINE.TXT": b"keep me"})
check(quiet(setup.setup, d, src, False), "setup on a disk Sonicware's update left")
check(read(d, "STOCK/ELZ_1.BIN") == SONIC7, "Sonicware's file moved into STOCK/")
check(read(d, "ELZ_1.BIN") == HAKO_NEW and not os.path.exists(os.path.join(d, "ELZ_1.bin")), "Hako's ELZ_1.BIN in the root, the old name gone")
check(read(d, "APP.BIN") == b"launcher" and read(d, "HELLO/HELLO.APP") == b"hello" and read(d, "STOCK/STOCK.APP") == b"stock",
      "the launcher and the apps copied")
check(read(d, "MINE.TXT") == b"keep me", "the owner's own file left alone")

check(quiet(setup.uninstall, d), "uninstall")
check(read(d, "ELZ_1.BIN") == SONIC7 and read(d, "STOCK/ELZ_1.BIN") == SONIC7, "Sonicware's file back in the root, still in STOCK/")
check(quiet(setup.setup, d, src, False) and read(d, "ELZ_1.BIN") == HAKO_NEW and read(d, "STOCK/ELZ_1.BIN") == SONIC7,
      "setup again: the round trip")

d = disk({"ELZ_1.BIN": HAKO_OLD})
check(quiet(setup.setup, d, src, False) and read(d, "ELZ_1.BIN") == HAKO_NEW, "an old Hako loader in the root is replaced")
check(read(d, "STOCK/ELZ_1.BIN") is None, "and not kept as stock")
check(not quiet(setup.uninstall, d), "uninstall with no stock file: refused")

d = disk({"ELZ_1.BIN": b"something else entirely" * 10})
check(not quiet(setup.setup, d, src, False) and read(d, "ELZ_1.BIN") == b"something else entirely" * 10,
      "an unknown root ELZ_1.BIN stops setup, untouched")
check(quiet(setup.setup, d, src, True) and read(d, "ELZ_1.BIN") == HAKO_NEW, "--force overwrites it")

d = disk({"ELZ_1.BIN": SONIC6, "STOCK/ELZ_1.BIN": SONIC7})
check(quiet(setup.setup, d, src, False) and read(d, "STOCK/ELZ_1.BIN") == SONIC7, "a newer stock file in STOCK/ is kept over an older root one")

d = disk({"STOCK/ELZ_1.BIN": update(0xC10A1C00, 9)})
check(not quiet(setup.uninstall, d) and read(d, "ELZ_1.BIN") is None, "uninstall refuses a stock file that isn't official")

shutil.rmtree(tmp)
print("%s setup.py: %d checks" % ("FAIL" if bad else "ok", n))
sys.exit(bad != 0)
