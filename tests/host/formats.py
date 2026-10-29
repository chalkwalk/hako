# SPDX-License-Identifier: MIT
"""The file formats in tools/hako, on the computer: LZ4 both ways (with the C unpacker,
sdk/lz4.h, when it is here), APP.BIN from an ELF, the update file (`hako image`, when here)."""
import os
import random
import struct
import subprocess
import sys
import zlib

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from hako import appfile, lz4  # noqa: E402
try:
    from hako import image  # noqa: E402
except ImportError:            # (the loader's layer not in this checkout)
    image = None

bad = n = 0


def check(ok, what):
    global bad, n
    n += 1
    if not ok:
        bad += 1
        print("FAIL", what)


def elf(entry, segs):
    """A minimal ELF32 little-endian with PT_LOAD segments [(addr, data, memsz)]."""
    ph = 52
    off = ph + 32 * len(segs)
    hdr = bytearray(b"\x7fELF\x01\x01\x01" + b"\0" * 9)
    hdr += struct.pack("<HHIIIIIHHHHHH", 2, 140, 1, entry, ph, 0, 0, 52, 32, len(segs), 40, 0, 0)
    body, phs = b"", b""
    for addr, data, memsz in segs:
        phs += struct.pack("<8I", 1, off + len(body), addr, addr, len(data), memsz, 7, 4)
        body += data
    return bytes(hdr) + phs + body


rng = random.Random(1)
tmp = os.path.join(ROOT, "work", "host", "formats")
os.makedirs(tmp, exist_ok=True)

# LZ4: Python both ways, then the C unpacker on Python's output
has_c = os.path.exists(os.path.join(ROOT, "sdk", "lz4.h"))
cc = subprocess.run(["gcc", "-std=c99", "-O1", "-I" + os.path.join(ROOT, "sdk"), os.path.join(ROOT, "tests/host/lz4.c"),
                     "-o", os.path.join(tmp, "lz4")]) if has_c else None
for name, data in [("empty", b""), ("one", b"x"), ("text", b"Hako " * 999 + b"end"),
                   ("noise", bytes(rng.getrandbits(8) for _ in range(5000))),
                   ("mixed", b"".join(bytes([rng.randrange(4)]) * rng.randrange(1, 300) for _ in range(400)))]:
    z = lz4.compress(data)
    check(lz4.decompress(z, len(data) + 16) == data, "lz4 round trip: " + name)
    if data and has_c and cc.returncode == 0:
        open(os.path.join(tmp, "in"), "wb").write(z)
        r = subprocess.run([os.path.join(tmp, "lz4"), os.path.join(tmp, "in"), os.path.join(tmp, "out"), str(len(data))])
        check(r.returncode == 0 and open(os.path.join(tmp, "out"), "rb").read() == data, "sdk/lz4.h unpacks: " + name)
check(not has_c or cc.returncode == 0, "tests/host/lz4.c builds")

# APP.BIN: two segments with a gap and .bss, as format 1 and 2
code, data = bytes(range(256)) * 4, b"DATA" * 8
path = os.path.join(tmp, "app.out")
open(path, "wb").write(elf(0xC1800010, [(0xC1800000, code, len(code)), (0xC1800800, data, len(data) + 64)]))
app = appfile.app_bin(path)
magic, fmt, lo, size, entry, crc = struct.unpack_from("<4s5I", app)
block = app[32:]
check((magic, fmt, lo, entry) == (b"eapp", 1, 0xC1800000, 0xC1800010), "APP.BIN header")
check(size == 0x800 + len(data) + 64 == len(block), "APP.BIN size: the gap and .bss stored")
check(block[:len(code)] == code and block[0x800:0x800 + len(data)] == data and not any(block[0x800 + len(data):]),
      "APP.BIN block: code, data, zeros")
check(crc == zlib.crc32(block) & 0xFFFFFFFF, "APP.BIN CRC")
packed = lz4.pack_app(app)
check(struct.unpack_from("<I", packed, 4)[0] == 2 and lz4.unpack_app(packed) == app, "format 2 round trip")
try:
    lz4.unpack_app(packed[:-1] + bytes([packed[-1] ^ 1]))
    check(False, "format 2: a damaged file is refused")
except ValueError:
    check(True, "")
open(path, "wb").write(elf(0xC1000000, [(0xC1000000, code, len(code))]))
try:
    appfile.app_bin(path)
    check(False, "APP.BIN: an app below 0xC1800000 is refused")
except SystemExit:
    check(True, "")

# the update file: written, checked, and a damaged one refused
if image:
    img = image.build_image(0, 2, 0, 0xC141B480, [(0xC141B480, code)])
    upd = image.build_container([(3, 0, 2, 0, img)])
    image.check(upd)
    check(upd[:4] == b"cmtd" and upd[44:48] == b"mmtd", "update file: container and image")
    for at in (30, len(upd) - 1):
        try:
            image.check(upd[:at] + bytes([upd[at] ^ 1]) + upd[at + 1:])
            check(False, "update file: a flipped byte at %d is refused" % at)
        except ValueError:
            check(True, "")

print("%s formats.py: %d checks" % ("FAIL" if bad else "ok", n))
sys.exit(bad != 0)
