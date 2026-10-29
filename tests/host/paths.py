# SPDX-License-Identifier: MIT
"""tools/hako/unit.py's install_path takes the same paths as the launcher (tests/host/paths.c)."""
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path.insert(0, os.path.join(ROOT, "tools"))
from hako import unit  # noqa: E402

bad = n = 0
for p, ok in re.findall(r'\{ "([^"]*)", ([01]) \}', open(os.path.join(ROOT, "tests/host/paths.c")).read()):
    n += 1
    try:
        got = unit.install_path("x", p) == p
    except SystemExit:
        got = False
    if got != (ok == "1"):
        print("FAIL %s: %d" % (p, got))
        bad += 1
print("%s paths.py: %d cases" % ("FAIL" if bad else "ok", n))
sys.exit(bad != 0)
