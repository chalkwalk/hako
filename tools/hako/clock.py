# SPDX-License-Identifier: MIT
"""The computer as the other end of the unit's MIDI clock, over USB with nothing else on it.

    hako clock lead [--bpm 120] [--seconds 20] [--wobble 2] [--gap 3]
        the computer leads: Start, 24 ticks a beat, Stop. --wobble moves each tick up to that
        many ms early or late; --gap stops the ticks for that many seconds halfway (a lost
        clock) and starts them again. With --watch, the app's lab text row 0 every 2 s.
    hako clock measure [--seconds 20]
        the unit leads: the ticks it sends, timed here: the tempo, the spread of the gaps, and
        how far each tick is from a straight line (the jitter without the tempo). Times are the
        computer's, so USB's own millisecond is on top of the unit's jitter.
    hako clock start | stop                 one Start or Stop
"""
import argparse
import os
import random
import select
import statistics
import threading
import time

from . import lab
from . import unit


class Leader:
    def __init__(self, port, bpm, wobble_ms=0.0):
        self.port, self.gap, self.wobble = port, 60.0 / bpm / 24, wobble_ms / 1000.0
        self.ticking, self.done = True, False
        self.thread = threading.Thread(target=self.run, daemon=True)

    def start(self):
        os.write(self.port.fd, b"\xFA")
        self.thread.start()

    def run(self):
        due = time.monotonic()
        while not self.done:
            due += self.gap
            at = due + (random.uniform(-self.wobble, self.wobble) if self.wobble else 0)
            left = at - time.monotonic()
            if left > 0:
                time.sleep(left)
            if self.ticking:
                os.write(self.port.fd, b"\xF8")

    def stop(self):
        self.done = True
        self.thread.join()
        os.write(self.port.fd, b"\xFC")


def stats(times):
    """(ticks, bpm, mean gap ms, sd ms, min, max, off-line sd ms, off-line peak ms)"""
    n = len(times) - 1
    gaps = [(q - p) * 1000 for p, q in zip(times, times[1:])]
    gap = (times[-1] - times[0]) / n
    off = [(t - times[0] - i * gap) * 1000 for i, t in enumerate(times)]
    return (n, 60 / (gap * 24), statistics.mean(gaps), statistics.pstdev(gaps), min(gaps), max(gaps),
            statistics.pstdev(off), max(abs(x) for x in off))


def lead(port, a):
    who = Leader(port, a.bpm, a.wobble)
    who.start()
    t0 = time.monotonic()
    gap_at = t0 + (a.seconds - a.gap) / 2 if a.gap else None
    try:
        while time.monotonic() < t0 + a.seconds:
            time.sleep(2 if a.watch else 0.1)
            now = time.monotonic()
            if gap_at and now >= gap_at:
                who.ticking = now >= gap_at + a.gap
                if who.ticking:
                    gap_at = None
            if a.watch:
                print("%5.1f s %s %s" % (now - t0, "ticks" if who.ticking else "none ",
                                         lab.rows(port).get(0, "(no row 0)")), flush=True)
    finally:
        who.stop()
    print("%d s at %g BPM, stopped" % (a.seconds, a.bpm))


def measure(port, a):
    times = []
    end = time.monotonic() + a.seconds
    while time.monotonic() < end:
        r, _, _ = select.select([port.fd], [], [], 0.2)
        if r:
            b = os.read(port.fd, 64)
            times += [time.monotonic()] * b.count(0xF8)
    if len(times) < 3:
        raise SystemExit("%d ticks: does the app send clock on USB?" % len(times))
    print("%u ticks, %.3f BPM; gap %.3f ms, sd %.3f, %.2f to %.2f; off the line sd %.3f ms, peak %.2f"
          % stats(times))


def main(argv=None):
    ap = argparse.ArgumentParser(prog="hako clock", description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("what", choices=("lead", "measure", "start", "stop"))
    ap.add_argument("--dev")
    ap.add_argument("--bpm", type=float, default=120)
    ap.add_argument("--seconds", type=float, default=20)
    ap.add_argument("--wobble", type=float, default=0)
    ap.add_argument("--gap", type=float, default=0)
    ap.add_argument("--watch", action="store_true")
    a = ap.parse_args(argv)
    path, _ = lab.wait_unit(a.dev)
    port = unit.Port(path)
    try:
        if a.what in ("start", "stop"):
            os.write(port.fd, b"\xFA" if a.what == "start" else b"\xFC")
        else:
            (lead if a.what == "lead" else measure)(port, a)
    finally:
        port.close()
    return 0
