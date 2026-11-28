# SPDX-License-Identifier: MIT
"""On-device tests, from Python: the helper a script under `hako test` or `hako film` uses.

    from hako.testing import connect
    u = connect()                       # waits for the unit; the app must be built with LAB
    u.step("start from the menu")       # a caption (the film's subtitles), printed
    u.press("OK"); u.key(12, hold=0.3); u.turn("TYPE", 3)
    u.expect(r"PLAY", row=0)            # waits up to 5 s for the text; a check that fails or passes
    u.check(u.hello().startswith("app TEMPLATE"), "the template is running")
    u.shot("out.png")
    u.run("work/apps/hello/APP.BIN")    # RAM-run an app first
    u.midi(0x90, 60, 100)               # MIDI to the app, as from the computer

A script fails if a check fails or it raises. `hako test` runs several and counts them.
"""
import re
import time

from . import lab
from . import unit as _unit

_shared = None


class Unit:
    def __init__(self, dev=None):
        path, self.who = lab.wait_unit(dev)
        self.port = _unit.Port(path)
        self.t0 = time.time()
        self.log, self.passed, self.failed = [], 0, 0
        self.before_run, self.after_run = [], []    # (hako film: the screen stops and starts)

    def note(self, **kw):
        kw["t"] = round(time.time() - self.t0, 3)
        self.log.append(kw)

    def step(self, text):
        print("  -", text, flush=True)
        self.note(step=text)

    def press(self, spec, hold=0.1):
        self.note(press=spec)
        lab.press(self.port, spec, hold)

    def key(self, n, hold=0.1):
        self.press(str(n), hold)

    def turn(self, enc, n):
        self.note(turn="%s %+d" % (enc, n))
        lab.turn(self.port, enc, n)

    def run(self, app, timeout=30.0):
        """RAM-run app (an APP.BIN) and connect to it once it answers in lab mode."""
        import os
        self.step("run " + os.path.basename(os.path.dirname(app)) + "/" + os.path.basename(app))
        for f in self.before_run:
            f()
        self.port.close()
        _unit.main([app])
        end = time.time() + timeout
        time.sleep(1.5)                     # the launcher leaves USB, the app comes on
        while time.time() < end:
            path, self.who = lab.wait_unit(None, end - time.time())
            if not self.who.startswith("launcher"):
                self.port = _unit.Port(path)
                for f in self.after_run:
                    f()
                return self.who
            time.sleep(0.5)
        raise SystemExit("the app did not come up in %d s" % timeout)

    def midi(self, *data):
        """Raw MIDI bytes to the app (a note: 0x90, 60, 100)."""
        import os
        os.write(self.port.fd, bytes(data))

    def hello(self):
        return lab.cmd(self.port, 0x10, want=0x50)[1:].decode()

    def rows(self):
        return lab.rows(self.port)

    def row(self, n):
        return self.rows().get(n, "")

    def wait_for(self, pattern, timeout=5.0, row=None):
        """The first match of pattern in the text (one row, or any), or None after timeout."""
        rx = re.compile(pattern)
        end = time.time() + timeout
        while True:
            got = self.rows()
            for k in ([row] if row is not None else sorted(got)):
                m = rx.search(got.get(k, ""))
                if m:
                    return m
            if time.time() >= end:
                return None
            time.sleep(0.2)

    def check(self, ok, what):
        print("  %s %s" % ("ok  " if ok else "FAIL", what), flush=True)
        self.note(check=what, ok=bool(ok))
        if ok:
            self.passed += 1
        else:
            self.failed += 1
        return ok

    def expect(self, pattern, timeout=5.0, row=None, what=None):
        m = self.wait_for(pattern, timeout, row)
        self.check(m, what or "/%s/%s" % (pattern, "" if row is None else " in row %d" % row))
        return m

    def shot(self, path):
        lab.shot(self.port, path)

    def close(self):
        self.port.close()


def connect(dev=None):
    """The unit, shared by every script of one run."""
    global _shared
    if _shared is None:
        _shared = Unit(dev)
    return _shared
