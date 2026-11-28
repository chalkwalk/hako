# SPDX-License-Identifier: MIT
"""Play into the unit's AUX IN from an audio interface's outputs: a WAV, or a test tone. The
counterpart of `hako listen`: run it in the background beside listen to record what came back.

    hako play FILE.WAV [--gain DB] [--out 1,2]
    hako play --tone HZ [--seconds S] [--db DB]     a sine (default -20 dBFS)
    hako play --tone HZ_L,HZ_R ...                  a sine on each side: a channel swap shows
    hako play ... --delay S                         start after S seconds (arm something first)

A test tone's period should not divide the 64-frame block (750, 375, 1500 Hz do): every block
would begin at the same point of the wave, and a fault tied to the blocks would look constant or
vanish. An odd frequency (543.2109 Hz) drifts through every phase.

What goes into AUX may reach the unit's outputs, and someone's headphones: keep tests short and
moderate. Needs sox and aplay.
"""
import argparse
import subprocess
import time

from . import audio


def file_channels(path):
    out = subprocess.run(["soxi", "-c", path], capture_output=True, text=True).stdout
    return int(out) if out.strip().isdigit() else 1


def remix(left, right, outs, n):
    """sox's remix: the source's channel left on outs[0], right on outs[1], silence elsewhere."""
    spec = ["0"] * n
    if len(outs) == 1:                      # one output: both sides mixed into it
        spec[outs[0]] = left if left == right else left + "," + right
    else:
        spec[outs[0]], spec[outs[1]] = left, right
    return spec


def main(argv=None):
    ap = argparse.ArgumentParser(prog="hako play", description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("wav", nargs="?")
    audio.add_args(ap)
    ap.add_argument("--out", default="1,2", help="the outputs cabled to AUX IN (default 1,2)")
    ap.add_argument("--tone", help="HZ, or HZ_L,HZ_R")
    ap.add_argument("--seconds", type=float, default=2.0)
    ap.add_argument("--db", type=float, default=-20.0)
    ap.add_argument("--gain", type=float, default=0.0)
    ap.add_argument("--delay", type=float, default=0.0)
    a = ap.parse_args(argv)
    if not a.wav and not a.tone:
        ap.error("a WAV or --tone")
    outs = audio.channels(a.out, a.channels)
    dev = audio.device(a)
    if a.tone:
        hz = a.tone.split(",")
        src = ["-r", str(a.rate), "-c", "2", "-n"]
        fx = ["synth", str(a.seconds), "sine", hz[0], "sine", hz[-1], "gain", str(a.db)]
        right = "2"
    else:
        src, fx = [a.wav], ["gain", str(a.gain)]
        right = "2" if file_channels(a.wav) > 1 else "1"
    sox = ["sox", "-q"] + src + ["-t", "raw", "-e", "signed", "-b", "32", "-L", "-r", str(a.rate), "-"]
    sox += fx + ["remix"] + remix("1", right, outs, a.channels)
    if a.delay:
        time.sleep(a.delay)
    p = subprocess.Popen(sox, stdout=subprocess.PIPE)
    r = subprocess.run(["aplay", "-q", "-D", dev, "-t", "raw", "-f", "S32_LE", "-r", str(a.rate),
                        "-c", str(a.channels)], stdin=p.stdout)
    p.wait()
    return r.returncode or p.returncode
