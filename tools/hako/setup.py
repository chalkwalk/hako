# SPDX-License-Identifier: MIT
"""Hako onto the unit's disk, or the stock firmware back, ready for the boot menu's SYSTEM UPDATE.

    hako setup [DISK]       keep Sonicware's ELZ_1.bin (the one your last update left in the
                            root) by moving it into STOCK/, then copy Hako's ELZ_1.BIN and its
                            disk (APP.BIN, the apps, STOCK/STOCK.APP) on
    hako uninstall [DISK]   put STOCK/ELZ_1.BIN (Sonicware's) back in the root

Then eject the disk and choose SYSTEM UPDATE on the unit: it flashes what is in the root.

DISK is where the unit's disk is mounted: hold OSCILLATOR while switching on, choose USB MSC, and
it appears on the computer (or the launcher's menu, once Hako runs). Without DISK, the one
mounted 8 MB FAT disk that looks like the unit's is used.

Nothing else on the disk is touched: other apps, their data, your files stay. A root ELZ_1.bin
that is neither Sonicware's (by SHA-256) nor Hako's stops `setup` unless --force: it may be
something you want. `--from DIR` takes Hako's files from DIR (ELZ_1.BIN and disk/, as in the
release zip) instead of this checkout's build (work/image, work/disk).
"""
import argparse
import os
import shutil
import struct

from . import stock

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
LOADER = 0xC141B480                         # where Hako's loader image loads


def candidates():
    """Mounted FAT disks of the unit's size (8 MB) that look like its disk."""
    out = []
    for line in open("/proc/mounts"):
        src, where, fs = line.split()[:3]
        where = where.replace("\\040", " ")
        if fs not in ("vfat", "msdos") or not src.startswith("/dev/"):
            continue
        try:
            st = os.statvfs(where)
        except OSError:
            continue
        if 4 << 20 <= st.f_blocks * st.f_frsize <= 16 << 20 and (
                stock.find(where, "ELZ_1.BIN") or stock.find(where, "APP.BIN") or stock.find(where, "STOCK")):
            out.append(where)
    return out


def the_disk(path):
    if path:
        if not os.path.isdir(path):
            raise SystemExit("%s: not a folder (where the unit's disk is mounted)" % path)
        return path
    c = candidates()
    if len(c) != 1:
        raise SystemExit("%s: give the unit's disk as DISK" % ("no disk like the unit's is mounted" if not c
                                                              else "more than one disk like the unit's: " + ", ".join(c)))
    return c[0]


def is_hako(data):
    """A loader image of ours: an update file whose SYSTEM part loads at the loader's address."""
    try:
        stock.firmware(data)
        return False
    except SystemExit:
        pass
    i = data.find(b"mmtd")
    j = data.find(b"sect", i)
    return data[:4] == b"cmtd" and i > 0 and j > 0 and struct.unpack_from("<I", data, j + 4)[0] == LOADER


def setup(disk, src, force):
    image = os.path.join(src, "ELZ_1.BIN") if os.path.exists(os.path.join(src, "ELZ_1.BIN")) \
        else os.path.join(ROOT, "work", "image", "ELZ_1.BIN")
    files = os.path.join(src, "disk") if os.path.isdir(os.path.join(src, "disk")) else os.path.join(ROOT, "work", "disk")
    if not os.path.exists(image) or not os.path.exists(os.path.join(files, "APP.BIN")):
        raise SystemExit("no Hako files at %s and %s: `make image disk`, or --from the release's folder" % (image, files))
    os.makedirs(os.path.join(disk, "STOCK"), exist_ok=True)
    old = stock.find(disk, "ELZ_1.BIN")
    if old:
        data = open(old, "rb").read()
        v = stock.official(data)
        if v:
            dst = stock.find(os.path.join(disk, "STOCK"), "ELZ_1.BIN") or os.path.join(disk, "STOCK", "ELZ_1.BIN")
            have = stock.official(open(dst, "rb").read()) if os.path.exists(dst) else None
            if have and tuple(map(int, have.split("."))) > tuple(map(int, v.split("."))):
                print("kept STOCK/ELZ_1.BIN (v%s); the root's v%s goes" % (have, v))
                os.remove(old)
            else:
                shutil.move(old, dst)
                print("kept Sonicware's v%s: moved to STOCK/ELZ_1.BIN" % v)
        elif is_hako(data):
            os.remove(old)
        elif not force:
            raise SystemExit("%s is neither Sonicware's nor Hako's: move it somewhere safe (or --force)" % old)
        else:
            os.remove(old)
    shutil.copyfile(image, os.path.join(disk, "ELZ_1.BIN"))
    for top, dirs, names in os.walk(files):
        rel = os.path.relpath(top, files)
        for d in dirs:
            if not stock.find(os.path.join(disk, rel), d.upper()):
                os.makedirs(os.path.join(disk, rel, d), exist_ok=True)
        for n in names:
            there = os.path.join(disk, rel)
            dst = stock.find(there, n.upper()) or os.path.join(there, n)
            shutil.copyfile(os.path.join(top, n), dst)
    os.sync()
    if not stock.find(os.path.join(disk, "STOCK"), "ELZ_1.BIN"):
        print("no Sonicware firmware in STOCK/: to keep the stock instrument, download v%s and run "
              "`hako stock THE.zip` once Hako runs (or copy its ELZ_1.bin into STOCK/)" % stock.TESTED)
    print("Hako is on the disk. Eject it, then choose SYSTEM UPDATE on the unit.")


def uninstall(disk):
    src = stock.find(os.path.join(disk, "STOCK"), "ELZ_1.BIN")
    if not src:
        raise SystemExit("no STOCK/ELZ_1.BIN: download Sonicware's firmware and copy its ELZ_1.bin to the root instead")
    data = open(src, "rb").read()
    stock.firmware(data)
    v = stock.official(data)
    if not v:
        raise SystemExit("STOCK/ELZ_1.BIN isn't one of Sonicware's official files: download theirs and copy it to the root")
    dst = stock.find(disk, "ELZ_1.BIN") or os.path.join(disk, "ELZ_1.BIN")
    shutil.copyfile(src, dst)
    os.sync()
    print("Sonicware's v%s is in the root. Eject the disk, then choose SYSTEM UPDATE on the unit." % v)
    print("Hako's apps stay on the disk, harmless; delete their folders and APP.BIN if you like.")


def main(argv=None, cmd="setup"):
    ap = argparse.ArgumentParser(prog="hako " + cmd, description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("disk", nargs="?", help="where the unit's disk is mounted")
    if cmd == "setup":
        ap.add_argument("--from", dest="src", default="", help="a folder with Hako's ELZ_1.BIN and disk/")
        ap.add_argument("--force", action="store_true", help="overwrite a root ELZ_1.bin that is neither Sonicware's nor Hako's")
    a = ap.parse_args(argv)
    disk = the_disk(a.disk)
    print("the unit's disk: %s" % disk)
    if cmd == "setup":
        setup(disk, a.src, a.force)
    else:
        uninstall(disk)
    return 0
