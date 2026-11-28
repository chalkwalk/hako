# SPDX-License-Identifier: MIT
"""`hako test` runs a script as `python3 SCRIPT` would: its own folder importable (a suite's shared
helper beside its scripts), a failed check or a raise a failure. No unit: connect() is stood in for."""
import io
import os
import sys
import tempfile
from contextlib import redirect_stdout

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from hako import test, testing  # noqa: E402

bad = n = 0


def check(ok, what):
    global bad, n
    n += 1
    if not ok:
        bad += 1
        print("FAIL", what)


class Stand:                    # what a script sees of the unit here: the counts only
    failed = 0


testing._shared = Stand()
testing.connect = lambda dev=None: testing._shared

d = tempfile.mkdtemp(dir=os.environ.get("TMPDIR"))
open(os.path.join(d, "helper.py"), "w").write("WORD = 'beside'\n")
open(os.path.join(d, "uses.py"), "w").write("from helper import WORD\nassert WORD == 'beside'\n")
open(os.path.join(d, "fails.py"), "w").write("raise SystemExit(2)\n")
for name, want in (("uses.py", True), ("fails.py", False)):
    with redirect_stdout(io.StringIO()):
        got = test.run(os.path.join(d, name))
    check(got == want, "%s: %s, not %s" % (name, got, want))
check(d not in sys.path, "the script's folder left on the path after it ran")
print("%s testrun.py: %d checks" % ("FAIL" if bad else "ok", n))
sys.exit(bad != 0)
