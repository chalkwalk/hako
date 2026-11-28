# SPDX-License-Identifier: MIT
"""A session on the unit as one MP4: the screen as it changed, the sound from its line out, and
the script's steps and presses as subtitles. The script is a `hako test` script (hako.testing).

    hako film SCRIPT OUT.mp4 [--use 1,2 --device hw:CARD=NAME,DEV=0]

Without --use there is no sound. With it, the audio interface is recorded as `hako listen` does:
only the inputs named are kept, in memory, before anything is written. The parts (screen.mp4,
take.wav, steps.srt, log.json) stay in OUT.parts/. Needs ffmpeg (with libass for the subtitles)
and arecord.
"""
import argparse
import json
import os
import subprocess
import threading
import time
import wave

import numpy as np

from . import audio, lab, test, testing


class Recorder:
    """arecord into memory, the kept channels only."""
    def __init__(self, a):
        self.keep = audio.channels(a.use, a.channels)
        self.n, self.rate, self.chunks = a.channels, a.rate, []
        self.p = subprocess.Popen(["arecord", "-q", "-t", "raw", "-D", audio.device(a), "-f", "S32_LE",
                                   "-r", str(a.rate), "-c", str(a.channels)], stdout=subprocess.PIPE)
        self.t0 = time.time()
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def run(self):
        frame = 4 * self.n
        while True:
            b = self.p.stdout.read(frame * 1024)
            if not b:
                return
            x = np.frombuffer(b[:len(b) // frame * frame], "<i4").reshape(-1, self.n)
            self.chunks.append(x[:, self.keep].copy())     # the rest dropped here

    def stop(self, path):
        self.p.terminate()
        self.thread.join()
        with wave.open(path, "wb") as w:
            w.setnchannels(len(self.keep))
            w.setsampwidth(4)
            w.setframerate(self.rate)
            w.writeframes(np.concatenate(self.chunks).astype("<i4").tobytes() if self.chunks else b"")


def stamp(t):
    t = max(t, 0)
    return "%02d:%02d:%02d,%03d" % (t // 3600, t // 60 % 60, int(t) % 60, int(t * 1000) % 1000)


def captions(log, end):
    """SRT from the log: steps, presses and turns, each until the next (8 s at most)."""
    said = []
    for e in log:
        if "step" in e:
            said.append((e["t"], e["step"]))
        elif "press" in e or "turn" in e:
            said.append((e["t"], "[%s]" % e.get("press", e.get("turn"))))
        elif "check" in e:
            said.append((e["t"], ("ok: " if e["ok"] else "FAIL: ") + e["check"]))
    out = []
    for i, (t, text) in enumerate(said):
        until = min(t + 8, said[i + 1][0] if i + 1 < len(said) else end)
        out.append("%d\n%s --> %s\n%s\n" % (i + 1, stamp(t), stamp(until), text))
    return "\n".join(out)


def main(argv=None):
    ap = argparse.ArgumentParser(prog="hako film", description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("script")
    ap.add_argument("out")
    ap.add_argument("--dev")
    ap.add_argument("--use", help="the audio inputs the unit is wired to, e.g. 1,2")
    audio.add_args(ap)
    a = ap.parse_args(argv)
    parts = a.out + ".parts"
    os.makedirs(parts, exist_ok=True)
    u = testing.connect(a.dev)
    rec = Recorder(a) if a.use else None
    segs, video = [], {"v": None, "written": 0}

    def start():                            # the screen of the app now on the port
        segs.append("screen-%d.mp4" % len(segs))
        video["v"] = lab.Video(u.port, os.path.join(parts, segs[-1]), t0=u.t0, start=video["written"])

    def stop():                             # before `u.run`: the port is about to go
        if video["v"]:
            video["v"].stop()
            video["written"], video["v"] = video["v"].written, None

    u.before_run.append(stop)
    u.after_run.append(start)
    start()
    try:
        ok = test.run(a.script)
    finally:
        time.sleep(1.0)
        stop()
        u.before_run.remove(stop)
        u.after_run.remove(start)
        end = time.time() - u.t0
        if rec:
            rec.stop(os.path.join(parts, "take.wav"))
    with open(os.path.join(parts, "screens.txt"), "w") as f:   # the segments, end to end
        f.writelines("file '%s'\n" % n for n in segs)
    subprocess.check_call(["ffmpeg", "-y", "-v", "error", "-f", "concat", "-safe", "0", "-i", "screens.txt",
                           "-c", "copy", "screen.mp4"], cwd=parts)
    json.dump(u.log, open(os.path.join(parts, "log.json"), "w"), indent=1)
    open(os.path.join(parts, "steps.srt"), "w").write(captions(u.log, end))
    cmd = ["ffmpeg", "-y", "-v", "error", "-i", "screen.mp4"]
    if rec:
        cmd += ["-itsoffset", "%.3f" % (rec.t0 - u.t0), "-i", "take.wav"]
    cmd += ["-vf", "pad=720:1040:0:0:black,subtitles=steps.srt:force_style="
            "'Alignment=2,FontSize=11,MarginV=6,Outline=0'", "-c:v", "libx264", "-pix_fmt", "yuv420p"]
    cmd += (["-c:a", "aac", "-b:a", "192k", "-shortest"] if rec else []) + [os.path.abspath(a.out)]
    subprocess.check_call(cmd, cwd=parts)
    print("wrote %s (%.1f s)%s" % (a.out, end, "" if ok else "; the script FAILED"))
    return 0 if ok else 1
