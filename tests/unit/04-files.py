# SPDX-License-Identifier: MIT
"""examples/04-files: SAVE writes FILES/DATA/COUNT.TXT on the unit's disk, and the list shows it.
Writes the unit's disk: a FILES/ folder, a few bytes (the USB disk must not be mounted)."""
from hako.testing import connect

u = connect()
u.run("work/apps/files/APP.BIN")
u.expect(r"^1:/FILES$", row=1, what="RAM-run: the default folder")
u.press("SAVE")
m = u.expect(r"saved: count (\d+)", row=11, timeout=8)
u.expect(r"^DATA\s+dir", what="DATA/ listed")
if m:
    n = int(m[1])
    u.press("SAVE")
    u.expect(r"saved: count %d" % (n + 1), row=11, timeout=8, what="the count read back and moved on")
