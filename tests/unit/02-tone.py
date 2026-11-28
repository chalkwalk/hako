# SPDX-License-Identifier: MIT
"""examples/02-tone: on and off, and the pitch by semitones (heard for about a second)."""
from hako.testing import connect

u = connect()
u.run("work/apps/tone/APP.BIN")
u.expect("silent", row=0)
u.expect(r"^440 Hz", row=1)
u.turn("TYPE", 12)
u.expect(r"^880 Hz", row=1, what="an octave up: 880 Hz")
u.turn("TYPE", -24)
u.expect(r"^220 Hz", row=1, what="an octave down: 220 Hz")
u.press("OK")
u.expect("playing", row=0)
u.press("OK")
u.expect("silent", row=0)
