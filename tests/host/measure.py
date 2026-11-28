# SPDX-License-Identifier: MIT
"""The sums behind `hako listen`, `clock`, `film` and `play`, on made-up signals."""
import os
import sys

import numpy as np

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from hako import clock, film, listen, play  # noqa: E402

bad = n = 0


def check(ok, what):
    global bad, n
    n += 1
    if not ok:
        bad += 1
        print("FAIL", what)


# listen: the pitch of a tone, pulses, a replayed block found
rate = 48000
t = np.arange(rate * 2) / rate
tone = 0.3 * np.sin(2 * np.pi * 543.2109 * t)
check(abs(listen.dominant(tone, rate) - 543.2109) < 0.5, "listen: the pitch of 543.21 Hz")
clicks = np.zeros(rate * 2)
clicks[100::rate // 4] = 1.0
cnt, ms = listen.pulses(clicks, rate)
check(cnt == 8 and abs(ms - 250) < 1, "listen: 8 pulses every 250 ms (%d, %.1f)" % (cnt, ms))
check(listen.dropouts(tone, rate) == [], "listen: no dropouts in a clean tone")
hurt = tone.copy()
at = 48000 + 64 * 7
hurt[at:at + 64] = hurt[at - 128:at - 64]
d = listen.dropouts(hurt, rate)
check(len(d) == 1 and abs(d[0] - at / rate) < 0.01, "listen: one replayed block at %.3f s (%s)" % (at / rate, d))

# clock: perfect ticks at 120 BPM
ticks = [i * 60 / 120 / 24 for i in range(97)]
s = clock.stats(ticks)
check(s[0] == 96 and abs(s[1] - 120) < 1e-6 and s[6] < 1e-9, "clock: 96 ticks at 120 BPM, no jitter")

# film's captions and play's remix
srt = film.captions([{"t": 0.0, "step": "go"}, {"t": 1.5, "press": "OK"}, {"t": 2.0, "check": "x", "ok": False}], 4.0)
check("00:00:00,000 --> 00:00:01,500\ngo" in srt and "[OK]" in srt and "FAIL: x" in srt, "film: captions")
check(play.remix("1", "2", [2, 3], 4) == ["0", "0", "1", "2"], "play: a stereo source on outputs 3-4")
check(play.remix("1", "2", [0], 2) == ["1,2", "0"], "play: both sides into one output")

print("%s measure.py: %d checks" % ("FAIL" if bad else "ok", n))
sys.exit(bad != 0)
