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
# a path only launcher 8 takes (FILE_LONG): refused before sending on launcher 7, saying why
LONG = "SYNTH/SOUNDS/STRINGS/ENSEMBLE/WARM/SLOW/PIANO_STRINGS1.SND"
for who, path, want in (("launcher 7", LONG, "needs launcher 8"), ("launcher 7", "SYNTH/SOUNDS/PIANO.SND", None),
                        ("launcher 8", LONG, None), ("launcher 7", "SYNTH.APP", None)):
    n += 1
    got = unit.too_old(who, path)
    if (want is None) != (got is None) or (want and want not in got):
        print("FAIL too_old(%s, %s): %r" % (who, path, got))
        bad += 1
print("%s paths.py: %d cases" % ("FAIL" if bad else "ok", n))
sys.exit(bad != 0)
