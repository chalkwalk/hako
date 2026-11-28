# SPDX-License-Identifier: MIT
"""Listen to the unit: record its line out through an audio interface (or read a WAV) and
report, per channel, the level, the dominant frequency, pulses (a clock or a metronome), and
with --dropouts the blocks the audio DMA played twice.

    hako listen --use 1,2 [--seconds 5] [--wav OUT.wav]    record the inputs the unit is wired to
    hako listen --file IN.wav [--dropouts]                 a recording already made

Many interfaces open only with all their inputs, and some of those may be microphones. The
recording is streamed into memory and every channel not named in --use is dropped there,
before anything is analysed or written: nothing else is ever kept.

--dropouts looks for a stretch of 64 samples equal to the 64 a block (128 samples) earlier,
which is what a missed DMA refill sounds like on the unit (the stale buffer played again);
it wants a steady, changing signal, a tone whose period does not divide 64 frames
(`hako play --tone 543.2109`).
"""
import argparse
import subprocess
import wave

import numpy as np

from . import audio


def read_wave(w):
    n, ch, width = w.getnframes(), w.getnchannels(), w.getsampwidth()
    x = np.frombuffer(w.readframes(n), dtype={2: np.int16, 4: np.int32}[width])
    return x.reshape(-1, ch).astype(np.float64) / float(2 ** (8 * width - 1)), w.getframerate()


def dominant(x, rate):
    """Frequency of the largest FFT peak (Hann window, parabolic interpolation), in Hz."""
    if len(x) < 1024:
        return 0.0
    spec = np.abs(np.fft.rfft((x - x.mean()) * np.hanning(len(x))))
    k = int(np.argmax(spec[1:])) + 1
    if 1 <= k < len(spec) - 1:
        a, b, c = np.log(spec[k - 1:k + 2] + 1e-12)
        k = k + 0.5 * (a - c) / (a - 2 * b + c)
    return k * rate / len(x)


def pulses(x, rate):
    """Rising edges through half the peak, one per 5 ms at most: (count, median interval ms)."""
    peak = np.max(np.abs(x))
    if peak < 0.01:
        return 0, 0.0
    hi = np.abs(x) > peak / 2
    kept = []
    for e in np.flatnonzero(hi[1:] & ~hi[:-1]):
        if not kept or e - kept[-1] > rate * 0.005:
            kept.append(e)
    if len(kept) < 2:
        return len(kept), 0.0
    return len(kept), float(np.median(np.diff(kept))) * 1000.0 / rate


def dropouts(x, rate, block=64):
    """Times (s) where 60 samples in a row equal those two blocks earlier, far more than usual."""
    d = np.abs(x[2 * block:] - x[:-2 * block])
    if len(d) < 1000:
        return []
    c = np.convolve(d, np.ones(60) / 60, "valid")
    med = np.median(c)
    out = []
    for h in np.flatnonzero(c < med / 8):
        if not out or h - out[-1] > rate // 100:
            out.append(h)
    return [(h + 2 * block) / rate for h in out]


def db(v):
    return 20 * np.log10(max(v, 1e-12))


def report(x, rate, find_dropouts=False):
    print("%d frames at %d Hz, %.2f s" % (len(x), rate, len(x) / rate))
    for c in range(x.shape[1]):
        s = x[:, c]
        rms, peak = float(np.sqrt(np.mean(s ** 2))), float(np.max(np.abs(s)))
        line = "ch %d: rms %6.1f dBFS  peak %6.1f dBFS" % (c + 1, db(rms), db(peak))
        if peak > 0.001:
            line += "  f %8.1f Hz" % dominant(s, rate)
            n, ms = pulses(s, rate)
            if n >= 2 and rms and peak / rms > 3:   # pulse-like: a high crest factor
                line += "  pulses %d every %.1f ms" % (n, ms)
            if find_dropouts:
                t = dropouts(s, rate)
                line += "  dropouts %d%s" % (len(t), (" at " + " ".join("%.2f" % v for v in t[:8])) if t else "")
        else:
            line += "  silent"
        print(line)


def main(argv=None):
    ap = argparse.ArgumentParser(prog="hako listen", description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("--file")
    audio.add_args(ap)
    ap.add_argument("--seconds", type=int, default=5)
    ap.add_argument("--use", help="the input channels to keep, e.g. 1,2 (required to record)")
    ap.add_argument("--wav", help="write the kept channels here")
    ap.add_argument("--dropouts", action="store_true")
    a = ap.parse_args(argv)
    if a.file:
        with wave.open(a.file, "rb") as w:
            x, rate = read_wave(w)
    else:
        if not a.use:
            raise SystemExit("--use is required: name the inputs the unit is wired to")
        keep = audio.channels(a.use, a.channels)
        p = subprocess.Popen(["arecord", "-q", "-t", "wav", "-D", audio.device(a), "-f", "S32_LE",
                              "-r", str(a.rate), "-c", str(a.channels), "-d", str(a.seconds), "-"],
                             stdout=subprocess.PIPE)
        with wave.open(p.stdout, "rb") as w:
            w._nframes = a.seconds * a.rate     # a pipe has no length in its header
            x, rate = read_wave(w)
        p.wait()
        x = x[:, keep]                      # the other channels are dropped here, in memory
        if a.wav:
            with wave.open(a.wav, "wb") as w:
                w.setnchannels(len(keep))
                w.setsampwidth(4)
                w.setframerate(rate)
                w.writeframes((np.clip(x, -1, 1 - 2 ** -31) * 2 ** 31).astype("<i4").tobytes())
        print("kept inputs %s of %d" % (a.use, a.channels))
    report(x, rate, a.dropouts)
    return 0
