# SPDX-License-Identifier: MIT
"""examples/03-midi: notes from the computer are shown (and play while held, briefly)."""
from hako.testing import connect

u = connect()
u.run("work/apps/midi/APP.BIN")
u.expect("keys: out", row=0)
u.midi(0x90, 60, 100)
u.midi(0x80, 60, 0)
u.expect(r"in 2", row=1)
u.expect(r"90 3C 64", what="note on C4 shown")
u.expect(r"80 3C 00", what="note off shown")
