# SPDX-License-Identifier: MIT
"""examples/01-hello: the console answers, a press is shown and counted."""
from hako.testing import connect

u = connect()
u.run("work/apps/hello/APP.BIN")
u.expect("press anything", row=0)
u.press("OK")
u.expect(r"button (down|up)\s+15", row=1)
u.expect(r"events [12]\b", row=2)          # (down and up may both be in)
u.turn("TYPE", 1)
u.expect(r"encoder\s+0\s+\+1", row=1)
