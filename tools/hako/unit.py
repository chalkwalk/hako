# SPDX-License-Identifier: MIT
"""The unit over USB MIDI: the launcher's protocol (sdk/appsysex.h). An app sent runs from
RAM, nothing written to the unit's disk; or a file is installed onto the disk. `hako run`,
`hako install`, `hako open`. tools/web/sendapp.html does the same from a browser (Web MIDI).

A running app that uses sdk/reload.h is asked to go to the launcher's menu first, and the unit
comes back on USB as the launcher in a few seconds. Linux only (ALSA raw MIDI); needs read and
write access to /dev/snd (the audio group).

Taking turns on a shared unit: HAKO_LOCK=/path/to/module.py:NAME names a Python module with
claim(NAME, wait=seconds) and touch(NAME); opening the port claims the unit (waiting up to
HAKO_LOCK_WAIT seconds, default 1800) and each message renews the claim.
"""
import argparse
import glob
import os
import re
import select
import struct
import subprocess
import sys
import time
import zlib

HEAD = bytes([0xF0, 0x7D, 0x45, 0x4C, 0x5A])
PING, BEGIN, DATA, RUN, MENU, FILE, WRITE, OPEN = 1, 2, 3, 4, 5, 6, 7, 8
FILE_LONG = 10                  # launcher 8: any path up to PATH_MAX; FILE when launcher 7's rule fits
PATH_MAX = 128
ACK, HELLO, NAK = 0x40, 0x41, 0x7F
CHUNK = 512


def encode7(data):
    out = bytearray()
    for i in range(0, len(data), 7):
        group = data[i:i + 7]
        out.append(sum((b >> 7) << k for k, b in enumerate(group)))
        out.extend(b & 0x7F for b in group)
    return bytes(out)


def message(cmd, payload=b""):
    return HEAD + bytes([cmd]) + payload + b"\xF7"


def install_path(src, as_name=None):
    """Where an install goes on the unit: NAME.APP into its own folder NAME/, or a file inside
    an app's folder, FOLDER/FILE or FOLDER/SUB/.../FILE, PATH_MAX bytes at most (an app's own
    data: SYNTH/SOUNDS/PIANO.SND)."""
    name = (as_name or os.path.basename(src)).upper()
    # folders 8.3 (the launcher lists the disk by short names); a file's name up to 15
    if not re.fullmatch(r"([A-Z0-9_-]{1,8}\.APP|[A-Z0-9_-]{1,8}(/[A-Z0-9_-]{1,8})*/[A-Z0-9_-]{1,15}\.[A-Z0-9_-]{1,3})", name) \
            or len(name) > PATH_MAX:
        raise SystemExit("install as NAME.APP, or FOLDER/FILE inside an app's folder (A-Z 0-9 _ -): give --as")
    return name


def fits_file(path):
    """launcher 7's rule, which every launcher takes as FILE: 32 bytes, two folders at most."""
    return len(path) <= 32 and path.count("/") <= 2


def too_old(who, path):
    """Why the launcher that answered `who` can't take path, or None."""
    m = re.match(r"launcher (\d+)", who or "")
    if m and int(m.group(1)) < 8 and not fits_file(path):
        return "%s: needs launcher 8 or later (the unit has %s; a newer Hako takes it)" % (path, who)
    return None


def messages(data, path=None):
    """(message, expected ACK seq) for the whole transfer after the PING: an app to run,
    or with path a file to install."""
    if path is None:
        if len(data) < 32 or data[:4] != b"eapp":
            raise SystemExit("not an APP.BIN (hako pack)")
        yield message(BEGIN, encode7(data[:32])), 0
        block = data[32:]
    else:
        sums = struct.pack("<II", len(data), zlib.crc32(data) & 0xFFFFFFFF)
        if fits_file(path):                                 # every launcher takes FILE
            yield message(FILE, encode7(path.encode().ljust(32, b"\0") + sums)), 0
        else:
            yield message(FILE_LONG, encode7(sums + path.encode())), 0
        block = data
    for seq, off in enumerate(range(0, len(block), CHUNK)):
        yield message(DATA, bytes([seq & 0x7F, seq >> 7 & 0x7F]) + encode7(block[off:off + CHUNK])), seq
    yield message(RUN if path is None else WRITE), 0


def find_device(quiet=False):
    try:
        cards = open("/proc/asound/cards").read()
    except OSError:
        cards = ""
    for m in re.finditer(r"^\s*(\d+)\s+\[.*?\]:.*\n\s*(.*)$", cards, re.M):
        if "ELZ_1" in m.group(0):
            devs = sorted(glob.glob("/dev/snd/midiC%sD*" % m.group(1)))
            if devs:
                return devs[0]
    if quiet:
        return None
    raise SystemExit("no ALSA card called ELZ_1: is the unit running the launcher or an app? (or give --dev)")



def _lock():
    """The turn-taking hook (HAKO_LOCK, above): (module, name), or (None, None)."""
    spec = os.environ.get("HAKO_LOCK")
    if not spec:
        return None, None
    path, _, name = spec.rpartition(":")
    import importlib.util
    s = importlib.util.spec_from_file_location("hako_lock", path)
    m = importlib.util.module_from_spec(s)
    s.loader.exec_module(m)
    return m, name


devlease, LEASE = _lock()


class Port:
    def __init__(self, path):
        if devlease:
            try:
                devlease.claim(LEASE, wait=float(os.environ.get("HAKO_LOCK_WAIT", 1800)))
            except Exception as e:
                raise SystemExit("the unit is someone else's turn: %s" % e)
        self.fd = os.open(path, os.O_RDWR)
        self.rx = bytearray()
        self.other = None       # a bytearray: what comes before our replies kept there (MIDI out)

    def close(self):
        os.close(self.fd)

    def send(self, msg):
        if devlease:
            devlease.touch(LEASE)
        os.write(self.fd, msg)

    def reply(self, timeout):
        """The next SysEx of ours from the unit, or None after timeout seconds."""
        end = time.time() + timeout
        while True:
            start = self.rx.find(HEAD)
            if start >= 0:
                stop = self.rx.find(b"\xF7", start)
                if stop >= 0:
                    msg = bytes(self.rx[start + len(HEAD):stop])
                    if self.other is not None:
                        self.other += self.rx[:start]
                    del self.rx[:stop + 1]
                    return msg
            left = end - time.time()
            if left <= 0:
                return None
            r, _, _ = select.select([self.fd], [], [], left)
            if r:
                self.rx += os.read(self.fd, 4096)


def ping(port, tries=3):
    for _ in range(tries):
        port.send(message(PING))
        r = port.reply(1.0)
        if r and r[0] == HELLO:
            return r[1:].decode("ascii", "replace")
    return None


def launcher(dev):
    """A port to the launcher's menu: asks a running app to go there if need be."""
    port = Port(dev or find_device())
    who = ping(port)
    if who is None:
        raise SystemExit("no answer: the launcher's menu, or an app using reload.h, must be running")
    print("unit:", who)
    port.who = who
    if who.startswith("launcher"):
        return port
    port.send(message(MENU))
    try:
        r = port.reply(2.0)
    except OSError:                         # it left USB before its ACK was read: on its way
        r = bytes([ACK])
    try:
        port.close()
    except OSError:
        pass
    if not r or r[0] != ACK:
        raise SystemExit("the app did not agree to go to the menu")
    print("to the launcher's menu ...", end="", flush=True)
    time.sleep(1.5)                         # the unit leaves USB and comes back
    end = time.time() + 20
    while time.time() < end:
        path = dev or find_device(quiet=True)
        if path and os.path.exists(path):
            try:
                port = Port(path)
                who = ping(port, 1)
                if who and who.startswith("launcher"):
                    print(" there")
                    port.who = who
                    return port
                port.close()
            except OSError:
                pass
        time.sleep(0.5)
    raise SystemExit("\nthe launcher did not come back on USB")


def send(port, data, path=None):
    total = len(data) - (32 if path is None else 0)
    t0 = time.time()
    for msg, seq in messages(data, path):
        for attempt in range(3):
            port.send(msg)
            try:
                r = port.reply(10.0 if msg[5] == WRITE else 2.0)    # writing the flash takes a while
            except OSError:
                if msg[5] == RUN:           # it left USB to start the app: that is the answer
                    break
                raise
            if r is None:
                continue
            if r[0] == NAK:
                raise SystemExit("refused: %s (code %d)" % (r[2:].decode("ascii", "replace"), r[1]))
            if r[0] == ACK and len(r) >= 3 and (r[1] | r[2] << 7) == seq:
                break
        else:
            raise SystemExit("no answer from the launcher")
        if msg[5] == DATA:
            done = min((seq + 1) * CHUNK, total)
            print("\r%d / %d KB" % (done >> 10, total >> 10), end="", flush=True)
    print("\nsent %d bytes in %.1f s; %s" % (total, time.time() - t0,
          "the app is starting" if path is None else "installed as " + path))


def open_app(port, name):
    """Start NAME.APP from the disk: an ACK, then the unit leaves USB; or the launcher's reason.
    The name "(BACK)": back to the app left as it was (sdk/resume.h)."""
    name = name.upper()
    if not name.endswith(".APP") and name != "(BACK)":
        name += ".APP"
    port.send(message(OPEN, name.encode("ascii")))
    r = port.reply(2.0)
    if r is None:
        raise SystemExit("no answer to OPEN: a launcher older than 2?")
    if r[0] == NAK:
        raise SystemExit("refused: %s" % r[2:].decode("ascii", "replace"))
    try:
        r = port.reply(5.0)                 # a NAK only if it could not be started
    except OSError:
        r = None                            # it left USB: the app is starting
    if r and r[0] == NAK:
        raise SystemExit("%s not started: %s" % (name, r[2:].decode("ascii", "replace")))
    print("%s is starting from the disk" % name)


def main(argv=None):
    ap = argparse.ArgumentParser(prog="hako run", description=__doc__.split("\n")[0])
    ap.add_argument("app", nargs="?")
    ap.add_argument("--dev", help="raw MIDI device, e.g. /dev/snd/midiC3D0")
    ap.add_argument("--install", action="store_true", help="write it to the unit's disk instead of running it")
    ap.add_argument("--as", dest="as_name", help="its name there (NAME.APP, or FOLDER/FILE)")
    ap.add_argument("--dump", help="write the messages to this file instead of sending them")
    ap.add_argument("--open", metavar="NAME", help="start NAME.APP from the unit's disk instead")
    a = ap.parse_args(argv)
    if a.open:
        open_app(launcher(a.dev), a.open)
        return
    if not a.app:
        ap.error("an app to send (or --open NAME)")
    data = open(a.app, "rb").read()
    path = install_path(a.app, a.as_name) if a.install else None
    if a.dump:
        with open(a.dump, "wb") as f:
            f.write(message(PING))
            for msg, _ in messages(data, path):
                f.write(msg)
        return
    check_app(a.app)
    port = launcher(a.dev)
    if path and too_old(port.who, path):
        raise SystemExit(too_old(port.who, path))
    send(port, data, path)


def check_app(app):
    """An app that calls outside itself hangs the unit (`hako check`). Its ELF beside it
    (app.out), if found, is checked first. HAKO_UNCHECKED=1 sends it anyway."""
    elf = os.path.join(os.path.dirname(app), "app.out")
    if not os.path.exists(elf):
        elf = None
    if elf is None or os.environ.get("HAKO_UNCHECKED"):
        return
    from . import check
    if check.main(["-q", elf]):
        sys.exit("%s calls outside itself: not sent (HAKO_UNCHECKED=1 to send it anyway)" % app)


