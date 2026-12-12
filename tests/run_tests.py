#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build and run the native C unit tests for the pure controller logic.

Run from the application directory: python3 tests/run_tests.py
"""

import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

PROJECT = Path(__file__).resolve().parent.parent
SOURCES = [
    "tests/test_app_pad.c",
    "components/app_pad/pad_stick.c",
]


def main() -> int:
    compiler = os.environ.get("CC") or shutil.which("cc") or shutil.which("gcc")
    if not compiler:
        print("no C compiler found (set CC)", file=sys.stderr)
        return 2
    with tempfile.TemporaryDirectory() as work:
        binary = Path(work) / "test_app_pad"
        command = [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror", "-o", str(binary)]
        command += [str(PROJECT / source) for source in SOURCES] + ["-lm"]
        subprocess.run(command, check=True)
        return subprocess.run([str(binary)]).returncode


if __name__ == "__main__":
    sys.exit(main())
