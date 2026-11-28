# SPDX-License-Identifier: MIT
"""The Apps page's catalogue logic (website/static/apps/catalogue.mjs) under node: catalogue_test.mjs
beside this, given the launcher's own path cases (tests/host/paths.c)."""
import json
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
if not shutil.which("node"):
    print("SKIP catalogue.py: no node")
    sys.exit(0)
cases = [[p, ok == "1"] for p, ok in re.findall(r'\{ "([^"]*)", ([01]) \}', open(os.path.join(HERE, "paths.c")).read())]
sys.exit(subprocess.run(["node", os.path.join(HERE, "catalogue_test.mjs"), json.dumps(cases)], cwd=ROOT).returncode)
