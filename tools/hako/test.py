# SPDX-License-Identifier: MIT
"""Run on-device test scripts (Python, using hako.testing) against the app running on the unit.

    hako test tests/unit/*.py [--dev /dev/snd/midiC3D0]

Each script passes if it runs to the end with no failed check. The last line is ALL PASS, or how
many failed; the exit status says the same.
"""
import argparse
import os
import runpy
import sys
import traceback

from . import testing


def run(path):
    """True if the script passed."""
    u = testing.connect()
    before = u.failed
    print(os.path.basename(path), flush=True)
    here = os.path.dirname(os.path.abspath(path))
    sys.path.insert(0, here)                # as `python3 SCRIPT`: a helper beside it imports
    try:
        runpy.run_path(path, run_name="__main__")
    except SystemExit as e:
        if e.code not in (None, 0):
            print("  FAIL exit:", e.code)
            return False
    except Exception:
        traceback.print_exc(limit=3)
        print("  FAIL raised")
        return False
    finally:
        sys.path.remove(here)
    return u.failed == before


def main(argv=None):
    ap = argparse.ArgumentParser(prog="hako test", description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("scripts", nargs="+")
    ap.add_argument("--dev")
    a = ap.parse_args(argv)
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    testing.connect(a.dev)
    bad = [s for s in a.scripts if not run(s)]
    for s in bad:
        print("failed:", s)
    print("ALL PASS" if not bad else "%d of %d FAILED" % (len(bad), len(a.scripts)))
    return 1 if bad else 0
