# SPDX-License-Identifier: MIT
"""Your own copy of Sonicware's firmware onto the unit, for the launcher's STOCK app to start.

    hako stock                the ELZ_1.bin already in the root of the unit's disk (left there by
                              your last Sonicware update) moved into STOCK/, if it is Sonicware's
    hako stock FILE           FILE: the zip from Sonicware's website, or the ELZ_1.bin in it
    hako stock FILE --check   only say whether STOCK can start it

It checks the file as STOCK (stock/main.c) does: an update file whose SYSTEM part is whole, its
sections below the loader's address (so never a loader of ours), and says whether it is one of
Sonicware's official files by its SHA-256. STOCK is tested with v7.0, the last release: get that
one if yours is older. Then it writes it to the unit's disk as STOCK/ELZ_1.BIN: a file copy when
the disk is mounted here (the launcher's menu showing), else over USB MIDI (about a minute).
STOCK.APP comes with Hako's disk. Then choose STOCK in the menu; it becomes the default, so the
unit starts the stock instrument at power-on, and MENU held at power-on gives the menu.

Nothing is flashed, and nothing of Sonicware's is in Hako: the file is your own download.
"""
import argparse
import hashlib
import io
import os
import shutil
import struct
import zipfile
import zlib

TOP, BOTTOM = 0xC141B480, 0xC0000000        # stock/main.c's STOCK_TOP (the loader), STOCK_BOTTOM
MAX = 6 << 20
TESTED = "7.0"
# Sonicware's official update files, by SHA-256 (of the files from their website; only hashes here)
OFFICIAL = {
    "1fcba4f456cf30751738c3ba70312d7078ce28449b78b4754807e3904ec1292a": "2.1",
    "c9770923b0ddcb4dff43590e569af63a93069088749150b91a37f0a5aa14c8bf": "3.0",
    "c6f273e11404bae46ac16bc11d0ca5e0bc14b40b55fb8b3d793f0408e286a67d": "4.0",
    "bca1b6d2647d1509e6a53cd0ee455eeba38fd4236142752c5005ba856baacb8d": "5.0",
    "342965e8e0029906b2602109cda1c721ab5e8264d6dd3637933826743221a357": "6.0",
    "488279efdb1da33b3fd007222e1f1fe67d4060da42877c2dfe0c5f01d0435ec9": "7.0",
}


def official(data):
    """The version if these are the bytes of one of Sonicware's official files, else None."""
    return OFFICIAL.get(hashlib.sha256(data).hexdigest())


def unit_disk():
    """Where the unit's disk is mounted here, or None."""
    from . import disk
    dev = disk.block_device()
    return disk.mounted_at(dev) if dev else None


def find(folder, name):
    """A file in folder whatever its case (FAT), or None."""
    try:
        for f in os.listdir(folder):
            if f.upper() == name:
                return os.path.join(folder, f)
    except OSError:
        pass
    return None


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
        if TOP <= addr < 0xC1800000:
            raise SystemExit("not Sonicware's firmware: it loads where Hako's loader runs (a loader image?)")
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
    ap.add_argument("file", nargs="?", help="Sonicware's zip, or the ELZ_1.bin in it (none: the one on the unit)")
    ap.add_argument("--check", action="store_true", help="only check it")
    ap.add_argument("--dev", help="raw MIDI device, e.g. /dev/snd/midiC3D0")
    a = ap.parse_args(argv)
    where = unit_disk()
    if a.file is None:                      # the file a Sonicware update left in the disk's root
        if not where:
            raise SystemExit("the unit's disk isn't mounted here: show the launcher's menu and mount it, or give a FILE")
        src = find(where, "ELZ_1.BIN")
        if not src:
            raise SystemExit("no ELZ_1.bin in the root of the unit's disk: download v%s from Sonicware's website and give it as FILE" % TESTED)
        data = open(src, "rb").read()
        if not official(data):
            raise SystemExit("%s isn't one of Sonicware's official files (Hako's loader, perhaps): download v%s from Sonicware's website and give it as FILE" % (src, TESTED))
    else:
        src, data = None, read(a.file)
    v = firmware(data)
    o = official(data)
    print("Sonicware firmware v%d.%d (build %d), %s: STOCK can start it" % (v + ("official" if o else "not an official file we know",)))
    if o != TESTED:
        print("STOCK is tested with v%s only: get v%s from Sonicware's website if you can" % (TESTED, TESTED))
    if a.check:
        return 0
    if where:                               # mounted here: a plain copy (or the move)
        os.makedirs(os.path.join(where, "STOCK"), exist_ok=True)
        dst = find(os.path.join(where, "STOCK"), "ELZ_1.BIN") or os.path.join(where, "STOCK", "ELZ_1.BIN")
        if src:
            shutil.move(src, dst)
        else:
            with open(dst, "wb") as f:
                f.write(data)
        os.sync()
        print("wrote %s; eject the disk (hako disk unit), then choose STOCK in the launcher's menu" % dst)
        return 0
    from . import unit
    unit.send(unit.launcher(a.dev), data, "STOCK/ELZ_1.BIN")
    print("now choose STOCK in the launcher's menu")
    return 0
