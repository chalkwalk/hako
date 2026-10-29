# SPDX-License-Identifier: MIT
"""Drive and watch the unit over USB MIDI (sdk/lab.h): press its controls, read its screen
and console text. The running app must be built with LAB (sdk/app.h has it on by default).

    hako hello                          is lab mode there? (the app and its build)
    hako screen video OUT.mp4 [--seconds 20] [--fps 25] [--percent 10]
                                        the screen as a video: changed rows, the rate what fits
    hako screen text                    the console's rows
    hako screen shot screen.png         a screenshot (about 2 s)
    hako screen crc                     the screen copy's CRC (has anything changed?)
    hako press OK [--hold 0.1]          a button by its printed name: OK, MENU, SAVE, UP, DOWN,
                                        PLUS, MINUS, TAP, OSCILLATOR, ARPSEQ, ENVELOPE, FILTER,
                                        EFFECTS; A+B holds A while B is pressed, let go in the
                                        other order; a number is a key (MENU+17)
    hako key 12 [--hold 0.3]            a keyboard key, 0-39 (controls.h's numbering)
    hako turn TYPE 3                    an encoder (TYPE, 1-4) by +3 detents (or -3)
    hako watch                          print the unit's control events as they happen
    hako hang                           stop the app in a loop: the soft restart (rescue.h)
                                        should bring the launcher back in about 4 s
    hako spin                           a livelock (a loop still kicking): back in about 28 s
    hako peek 0x01C110E4                read a 32-bit word (a register); nothing is written
    hako recover                        after a reset or hang: wait for the unit on USB (60 s)
                                        and get it to the launcher's menu, ready for `run`
    hako open NAME                      start NAME.APP from the unit's disk (the launcher's menu
                                        as if picked there; from an app, via the menu); then
                                        waits until the app answers (one with sdk/lab.h)
    hako open "(BACK)"                  to the menu and back to the app as it was (an app with
                                        APP_RESUME, sdk/resume.h)

--dev /dev/snd/midiCxD0 names the port; otherwise the ALSA card "ELZ_1" is found. An app's
own names for the buttons go in ALIASES (a tool of its own adds them: ALIASES["KEEP"] = "PLUS").
"""
import argparse
import os
import queue
import struct
import subprocess
import sys
import threading
import time
import zlib

import numpy as np

from . import unit as sendapp

EV_KEY_DOWN, EV_KEY_UP, EV_BTN_DOWN, EV_BTN_UP, EV_ENC = 1, 2, 3, 4, 5
BUTTONS = dict(OSCILLATOR=0, ARPSEQ=1, MINUS=2, MENU=3, ENVELOPE=4, PLUS=6, DOWN=7,
               FILTER=8, SAVE=10, UP=11, EFFECTS=12, TAP=14, OK=15)
ENCODERS = {"TYPE": 0, "1": 1, "2": 2, "3": 3, "4": 4}
# An app's own names for buttons, to the printed names (empty here; an app's tools fill it)
ALIASES = {}


def button(name):
    """A button's number: a printed name, or an app's own name for it (ALIASES)."""
    n = name.upper()
    return BUTTONS[ALIASES.get(n, n)]


EVENT_NAMES = {EV_KEY_DOWN: "key down", EV_KEY_UP: "key up", EV_BTN_DOWN: "button down",
               EV_BTN_UP: "button up", EV_ENC: "encoder"}


def cmd(port, c, payload=b"", want=None, timeout=2.0):
    port.send(sendapp.message(c, bytes(payload)))
    if want is None:
        return None
    r = port.reply(timeout)
    if r is None or r[0] != want:
        raise SystemExit("no answer to lab command 0x%02x: is a LAB app running?" % c)
    return r


def event(port, typ, ident, delta=0):
    cmd(port, 0x11, [typ, ident, (delta + 64) & 0x7F], want=0x40)


def png(path, w, h, rows):
    raw = b"".join(b"\0" + r for r in rows)
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def decode7n(b):
    """A number sent as 7-bit groups, low first."""
    return sum(x << (7 * i) for i, x in enumerate(b))


def wait_unit(dev, timeout=60.0):
    """The unit's MIDI device once something on it answers PING (after a reset it takes the
    loader, the launcher and maybe the default app a few seconds to come back on USB)."""
    end = time.time() + timeout
    while time.time() < end:
        path = dev or sendapp.find_device(quiet=True)
        if path and os.path.exists(path):
            try:
                port = sendapp.Port(path)
                who = sendapp.ping(port, 1)
                port.close()
                if who:
                    return path, who
            except OSError:
                pass
        time.sleep(0.5)
    raise SystemExit("the unit did not answer on USB in %.0f s: it needs a hand (power off and on)" % timeout)


def decode7(b):
    out = bytearray()
    i = 0
    while i < len(b):
        top = b[i]
        i += 1
        for k in range(7):
            if i >= len(b):
                break
            out.append(b[i] | (top >> k & 1) << 7)
            i += 1
    return bytes(out)


def pixels(b):
    """decode7, whole frames' worth at a time: BGR565 words."""
    a = np.frombuffer(b, np.uint8)
    n = len(a) // 8 * 8
    g = a[:n].reshape(-1, 8)
    out = (g[:, 1:] | ((g[:, :1] >> np.arange(7, dtype=np.uint8)) & 1) << 7).ravel()
    if len(a) > n:
        out = np.concatenate((out, np.frombuffer(decode7(b[n:]), np.uint8)))
    return out.astype(np.uint8).tobytes()


class Video:
    """The screen into OUT.mp4 while the port goes on working: this thread reads everything from
    the unit, and what isn't video waits in a queue for port.reply. Frame times are the computer's,
    so a 25 fps file holds each frame until the next arrives."""
    RATE = 25

    def __init__(self, port, path, fps=25, percent=10, t0=None, start=0):
        self.port, self.fps, self.percent = port, fps, percent
        self.paused = threading.Event()     # pause(): someone else reads the port (MIDI out captured)
        self.halt = False                   # pausing: no keep-alive (it would start the stream again)
        self.fb = np.zeros((320, 240), np.uint16)
        self.q, self.lock = queue.Queue(), threading.Lock()
        self.raw_reply, self.raw_send = port.reply, port.send
        port.reply, port.send = self.reply, self.send
        self.stopped, self.frames, self.rows, self.work, self.written = False, 0, 0, 0, start   # (a later segment)
        self.ff = subprocess.Popen(["ffmpeg", "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "240x320",
                                    "-r", str(self.RATE), "-i", "-", "-c:v", "libx264", "-preset", "veryfast", "-crf", "14",
                                    # three times the size first: 4:2:0 at 240x320 smears coloured text
                                    "-vf", "scale=720:960:flags=neighbor", "-pix_fmt", "yuv420p", path], stdin=subprocess.PIPE)
        self.t0, self.since = t0 or time.time(), time.time()     # (since: this segment's start)
        self.wq = queue.Queue()             # frames for ffmpeg: its own thread, so the port's reader
        self.writer = threading.Thread(target=self.write, daemon=True)  # never waits on the encoder
        self.writer.start()
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()
        self.ask(1)

    def ask(self, new):
        self.send(sendapp.message(0x18, bytes([self.fps, self.percent, new])))

    def send(self, msg):
        with self.lock:
            try:
                self.raw_send(msg)
            except OSError:                 # the port has gone (a crash, the launcher): the
                if msg[:len(sendapp.HEAD) + 1] != sendapp.HEAD + bytes([0x18]):
                    raise                   # video's own asks don't matter then; the rest do

    def reply(self, timeout):
        try:
            return self.q.get(timeout=timeout)
        except queue.Empty:
            return None

    def frame(self):
        v = self.fb
        rgb = np.stack(((v & 31) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v >> 11) * 255 // 31), axis=2).astype(np.uint8)
        data = rgb.tobytes()
        want = int((time.time() - self.t0) * self.RATE) + 1
        if want > self.written:
            self.wq.put((data, want - self.written))
            self.written = want

    def write(self):
        while True:
            item = self.wq.get()
            if item is None:
                return
            for _ in range(item[1]):
                self.ff.stdin.write(item[0])

    def run(self):
        last = time.time()
        while not self.stopped:
            if self.paused.is_set():        # (the unit stops sending a second after the last ask)
                time.sleep(0.02)
                continue
            try:
                r = self.raw_reply(0.05)
            except OSError:                 # the port has gone: the last picture holds
                break
            if time.time() - last > 1 and not self.halt:
                self.ask(0)                 # still here: the unit stops by itself otherwise
                last = time.time()
            if r is None:
                continue
            if r[0] in (0x55, 0x5E) and max(r) >= 0xF8:
                r = bytes(b for b in r if b < 0xF8)     # MIDI clock out lands inside SysEx too
            if r[0] == 0x55:
                y, x, n = r[1] | r[2] << 7, r[3] | r[4] << 7, r[5] | r[6] << 7
                try:
                    self.fb[y, x:x + n] = np.frombuffer(pixels(r[7:]), "<u2", n)
                except (ValueError, IndexError):  # a row cut short: the next frame mends it
                    pass
            elif r[0] == 0x5E:
                self.frames += 1
                self.rows += r[4] | r[5] << 7
                self.work += (r[6] | r[7] << 7) / 10000.0
                self.frame()
            else:
                self.q.put(r)

    def pause(self):
        """The stream stopped at the unit, what was on its way read here, then the port left to
        the caller: else both read halves of each other's messages (a capture of MIDI out)."""
        self.halt = True
        self.send(sendapp.message(0x18, bytes([0, 0, 0])))
        time.sleep(0.3)
        self.paused.set()
        time.sleep(0.1)                     # a read under way ends
        while not self.q.empty():           # replies already read go back to the port's own
            self.port.rx[:0] = sendapp.HEAD + self.q.get() + b"\xF7"
        self.port.reply, self.port.send = self.raw_reply, self.raw_send    # the port as it was

    def resume(self):
        self.frame()                        # the pause held the last picture
        self.port.reply, self.port.send = self.reply, self.send
        self.halt = False
        self.paused.clear()
        self.ask(1)                         # the whole screen again: rows were missed

    def stop(self):
        self.paused.clear()
        self.send(sendapp.message(0x18, bytes([0, 0, 0])))
        self.stopped = True
        self.thread.join()
        try:
            while self.raw_reply(0.1):      # what was on its way, so the next reply is the next
                pass
        except OSError:
            pass
        self.frame()
        self.wq.put(None)
        self.writer.join()
        self.ff.stdin.close()
        self.ff.wait()
        self.port.reply, self.port.send = self.raw_reply, self.raw_send
        t = time.time() - self.since
        self.summary = "video: %d frames in %.1f s, %.1f fps; %.0f rows a frame; %.1f %% CPU" % (
            self.frames, t, self.frames / t, self.rows / max(self.frames, 1), self.work / t * 100)
        print(self.summary)


def shot(port, path):
    hello = cmd(port, 0x10, want=0x50)
    w, h = (int(x) for x in hello[1:].decode().split()[2:4])
    cmd(port, 0x13, [0, 0, h & 0x7F, h >> 7])
    rows = [b"\0" * 3 * w] * h
    t0 = time.time()
    while True:
        r = port.reply(3.0)
        if r is None:
            raise SystemExit("the screenshot stopped")
        if r[0] == 0x5F:
            break
        if r[0] != 0x53:
            continue
        y = r[1] | r[2] << 7
        px = decode7(r[3:])
        rgb = bytearray()
        for x in range(w):
            v = px[2 * x] | px[2 * x + 1] << 8      # BGR565 (lcd.h)
            b5, g6, r5 = v >> 11, v >> 5 & 63, v & 31
            rgb += bytes((r5 * 255 // 31, g6 * 255 // 63, b5 * 255 // 31))
        rows[y] = bytes(rgb)
    png(path, w, h, rows)
    print("%s: %dx%d in %.1f s" % (path, w, h, time.time() - t0))


def rows(port):
    """The console's text rows, {row: text} (the app's lab text)."""
    cmd(port, 0x12)
    out = {}
    while True:
        r = port.reply(1.0)
        if r is None:
            return out
        if r[0] == 0x52:
            out[r[1]] = r[2:].decode("ascii", "replace").rstrip()


def press(port, spec, hold=0.1):
    """A button by name, or a key by number; A+B holds A while B is pressed."""
    ids = [(EV_KEY_DOWN, EV_KEY_UP, int(b)) if b.isdigit() else (EV_BTN_DOWN, EV_BTN_UP, button(b))
           for b in spec.split("+")]       # a number is a key: MENU+17 holds MENU for key 17
    for i, (down, up, ident) in enumerate(ids):
        if i:
            time.sleep(0.05)
        event(port, down, ident)
    time.sleep(hold)
    for i, (down, up, ident) in enumerate(reversed(ids)):
        if i:
            time.sleep(0.05)
        event(port, up, ident)


def turn(port, enc, n):
    """An encoder (TYPE, 1-4) by n detents."""
    for _ in range(abs(n)):
        event(port, EV_ENC, ENCODERS[enc.upper()], 1 if n > 0 else -1)
        time.sleep(0.02)


def main(argv=None):
    ap = argparse.ArgumentParser(prog="hako", description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("what")
    ap.add_argument("args", nargs="*")
    ap.add_argument("--dev")
    ap.add_argument("--hold", type=float, default=0.1)
    ap.add_argument("--seconds", type=float, default=20)
    ap.add_argument("--fps", type=int, default=25)
    ap.add_argument("--percent", type=int, default=10)
    a = ap.parse_args(argv)
    if a.what == "recover":
        path, who = wait_unit(a.dev)
        print("unit:", who)
        sendapp.launcher(path).close()      # asks an app to go to the menu if need be
        print("ready: hako run APP.BIN")
        return
    if a.what == "launch":
        if not a.args:
            raise SystemExit("hako open NAME (NAME.APP on the unit's disk)")
        path, _ = wait_unit(a.dev)
        sendapp.open_app(sendapp.launcher(path), a.args[0])
        end = time.time() + 30              # it leaves USB, the app comes back on it
        while time.time() < end:
            time.sleep(1.0)
            path, who = wait_unit(a.dev, end - time.time())
            if not who.startswith("launcher"):
                print("unit:", who)
                return
        raise SystemExit("still the launcher after 30 s: not started?")
    if a.what == "run":
        if a.args:                          # before waiting: a refused app never waits
            sendapp.check_app(a.args[0])
        wait_unit(a.dev)
        return sendapp.main(a.args + (["--dev", a.dev] if a.dev else []))
    port = sendapp.Port(a.dev or sendapp.find_device())
    if a.what == "hello":
        print(cmd(port, 0x10, want=0x50)[1:].decode())
    elif a.what == "text":
        got = rows(port)
        for k in sorted(got):
            print("%2d %s" % (k, got[k]))
    elif a.what == "video":
        v = Video(port, a.args[0] if a.args else "screen.mp4", a.fps, a.percent)
        time.sleep(a.seconds)
        v.stop()
    elif a.what == "shot":
        shot(port, a.args[0] if a.args else "screen.png")
    elif a.what == "crc":
        r = cmd(port, 0x14, want=0x54)
        print("%08x" % sum(r[1 + i] << (7 * i) for i in range(5)))
    elif a.what in ("press", "key"):
        press(port, a.args[0], a.hold)
    elif a.what == "turn":
        turn(port, a.args[0], int(a.args[1]))
    elif a.what == "watch":
        cmd(port, 0x15, [1], want=0x40)
        try:
            while True:
                r = port.reply(3600)
                if r and r[0] == 0x56:
                    print(EVENT_NAMES.get(r[1], r[1]), r[2], r[3] - 64, flush=True)
        except KeyboardInterrupt:
            cmd(port, 0x15, [0])
    elif a.what == "peek":
        addr = int(a.args[0], 0)
        r = cmd(port, 0x17, [addr >> (7 * i) & 0x7F for i in range(5)], want=0x57)
        print("%08x: %08x" % (decode7n(r[1:6]), decode7n(r[6:11])))
    elif a.what in ("hang", "spin"):
        r = cmd(port, 0x16, a.what.upper().encode(), want=0x40)
        print("hung (watchdog %s): an app on sdk/app.h is back at the launcher in about 5 s; "
              "an older one needs %s" % ("running" if r[1] else "off",
                                         "the watchdog (8 s, the unit switches off)" if r[1] else
                                         "a hand: three clicks or the power switch"))
    else:
        ap.error("unknown: " + a.what)


