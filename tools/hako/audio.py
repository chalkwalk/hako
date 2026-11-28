# SPDX-License-Identifier: MIT
"""The audio interface the unit is cabled to, shared by `hako listen` and `hako play`: its ALSA
name (--device, or HAKO_AUDIO; `arecord -L` lists them, e.g. hw:CARD=U192k,DEV=0) and how many
channels it opens with (--channels, or HAKO_AUDIO_CHANNELS; many interfaces open only with all
of them)."""
import os


def add_args(ap):
    ap.add_argument("--device", default=os.environ.get("HAKO_AUDIO"),
                    help="the ALSA device (or HAKO_AUDIO)")
    ap.add_argument("--channels", type=int, default=int(os.environ.get("HAKO_AUDIO_CHANNELS", "2")),
                    help="the channels the device opens with (or HAKO_AUDIO_CHANNELS; default 2)")
    ap.add_argument("--rate", type=int, default=48000)


def device(a):
    if not a.device:
        raise SystemExit("name the audio interface: --device hw:CARD=NAME,DEV=0 or HAKO_AUDIO "
                         "(`arecord -L` lists them)")
    return a.device


def channels(spec, most):
    """'1,2' -> [0, 1], each 1..most."""
    out = [int(c) - 1 for c in spec.split(",")]
    if any(c < 0 or c >= most for c in out):
        raise SystemExit("channels are 1..%d" % most)
    return out
