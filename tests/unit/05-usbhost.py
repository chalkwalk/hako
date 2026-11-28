# SPDX-License-Identifier: MIT
"""examples/05-usbhost: with the computer on the port it stays a device (the host side needs a
hand: the cable swapped for a keyboard or a stick, then three clicks back)."""
from hako.testing import connect

u = connect()
u.run("work/apps/usbhost/APP.BIN")
u.expect(r"device \(a computer\)", row=0)
u.expect(r"no MIDI device", row=1)
