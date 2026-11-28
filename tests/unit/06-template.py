# SPDX-License-Identifier: MIT
"""examples/06-template: starts, counts events, shows the input level."""
from hako.testing import connect

u = connect()
u.run("work/apps/template/APP.BIN")
u.expect("keys or MIDI play", row=0)
u.expect(r"input peak \d+", row=2)
u.press("UP")
u.expect(r"event [12]\b", row=1)
