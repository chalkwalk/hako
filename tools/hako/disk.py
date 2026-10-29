# SPDX-License-Identifier: MIT
"""Who writes the unit's USB disk: the computer or the unit (sdk/usbmsc.h, reload.h's DISK).

    hako disk               ask
    hako disk unit          give it to the unit: unmounted and ejected here first, then the
                            computer sees no medium and the unit may SAVE any time
    hako disk computer      give it back: the computer is told the medium changed and reads
                            it afresh (mount it as usual)

An app may keep the choice over a restart; most give it back to the computer when they
start. --dev /dev/snd/midiCxD0 names the MIDI port; otherwise the ALSA card "ELZ_1".
"""
import argparse
import glob
import os
import subprocess
import sys
import time

from . import unit as sendapp

DISK = 0x08


def block_device():
    """The unit's disk here (/dev/sdX), or None."""
    for p in glob.glob("/dev/disk/by-id/usb-Homebrew_ELZ_1_disk*"):
        if "-part" not in p:
            return os.path.realpath(p)
    return None


def mounted_at(dev):
    for line in open("/proc/mounts"):
        src, where = line.split()[:2]
        if src.startswith(dev):
            return where.replace("\\040", " ")
    return None


def has_medium(dev):
    try:
        return int(open("/sys/block/%s/size" % os.path.basename(dev)).read()) > 0
    except OSError:
        return False


def wait_medium(dev, want=True, timeout=12.0):
    """Linux notices a medium coming or going by polling: wait for it (a few seconds)."""
    end = time.time() + timeout
    while has_medium(dev) != want and time.time() < end:
        time.sleep(0.5)
    time.sleep(0.5 if want else 0)          # the partition's node follows
    return has_medium(dev) == want


def let_go(dev):
    """Eject the unit's disk here, so the unit knows the computer holds no cached copy. A
    user can only eject a mounted disk (gio), so an unmounted one is mounted first (never
    udisksctl power-off: that cuts the unit's USB)."""
    where = mounted_at(dev)
    end = time.time() + 8.0                 # udisks may not know the disk yet: try again
    while not where and has_medium(dev) and time.time() < end:
        subprocess.run(["udisksctl", "mount", "-b", dev + "1"], check=False,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        where = mounted_at(dev) or time.sleep(0.5)
    if where:
        subprocess.run(["gio", "mount", "-e", where], check=False)


def ask(port, payload=b""):
    port.send(sendapp.message(DISK, payload))
    r = port.reply(2.0)
    if r is None:
        raise SystemExit("no answer: is an app with the disk (sdk/reload.h) running?")
    return r[0], r[1:].decode("ascii", "replace")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("who", nargs="?", choices=["unit", "computer"])
    ap.add_argument("--dev")
    a = ap.parse_args(argv)
    port = sendapp.Port(a.dev or sendapp.find_device())
    dev = block_device()
    if a.who == "unit":
        if dev:
            wait_medium(dev, True, 4.0)     # just given back: it may not be here yet
            let_go(dev)
        code, text = ask(port, b"\x01")
        if dev and code == sendapp.HELLO:
            wait_medium(dev, False)
    elif a.who == "computer":
        code, text = ask(port, b"\x00")
        if dev and code == sendapp.HELLO and not wait_medium(dev, True):
            text += " (the computer has not seen it yet)"
    else:
        code, text = ask(port)
    print(text)
    return 0 if code == sendapp.HELLO else 1


