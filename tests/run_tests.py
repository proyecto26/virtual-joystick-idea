#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run the native C unit tests and the Host simulator replay checks.

Run from anywhere inside an esp-mosaico-vibe workspace, with the same Python
environment used for mosaico.py:

    python3 tests/run_tests.py            # unit tests and every replay
    python3 tests/run_tests.py --unit     # unit tests only

Each replay in tests/replays/ holds the input events and a list of checkpoints.
A checkpoint runs the headless simulator for its frame count and compares the
listed fields of the state output.
"""

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

PROJECT = Path(__file__).resolve().parent.parent
WORKSPACE_CLI = PROJECT.parent.parent / "mosaico.py"
# Each native unit test target and the sources it compiles.
UNIT_TARGETS = {
    "test_app_pad": [
        "tests/test_app_pad.c",
        "components/app_pad/pad_stick.c",
        "components/app_pad/pad_packet.c",
    ],
    "test_app_game": [
        "tests/test_app_game.c",
        "components/app_game/app_game.c",
        "components/app_pad/pad_stick.c",
    ],
}


def run_unit_tests() -> bool:
    compiler = os.environ.get("CC") or shutil.which("cc") or shutil.which("gcc")
    if not compiler:
        print("no C compiler found (set CC)", file=sys.stderr)
        return False
    passed = True
    with tempfile.TemporaryDirectory() as work:
        for name, sources in UNIT_TARGETS.items():
            binary = Path(work) / name
            command = [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror", "-o", str(binary)]
            command += [str(PROJECT / source) for source in sources] + ["-lm"]
            subprocess.run(command, check=True)
            passed = subprocess.run([str(binary)]).returncode == 0 and passed
    return passed


def simulate(scenario: Path, frames: int, state_path: Path) -> dict:
    command = [
        sys.executable,
        str(WORKSPACE_CLI),
        "game",
        "sim",
        "--project",
        str(PROJECT),
        "--headless",
        "--frames",
        str(frames),
        "--scenario",
        str(scenario),
        "--state-output",
        str(state_path),
    ]
    subprocess.run(command, check=True, stdout=subprocess.DEVNULL)
    return json.loads(state_path.read_text(encoding="utf-8"))


def run_replay(scenario: Path, work: Path) -> bool:
    spec = json.loads(scenario.read_text(encoding="utf-8"))
    passed = True
    for checkpoint in spec.get("checkpoints", []):
        frames = int(checkpoint["frames"])
        state = simulate(scenario, frames, work / f"{scenario.stem}-{frames}.json")
        for key, expected in checkpoint["expect"].items():
            if state.get(key) != expected:
                print(f"FAIL {scenario.name} @{frames}: {key}={state.get(key)!r}, expected {expected!r}")
                passed = False
    print(f"{'ok  ' if passed else 'FAIL'} {scenario.name}")
    return passed


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--unit", action="store_true", help="run only the native unit tests")
    args = parser.parse_args()
    passed = run_unit_tests()
    if not args.unit:
        if not WORKSPACE_CLI.is_file():
            print(f"mosaico.py not found at {WORKSPACE_CLI}", file=sys.stderr)
            return 2
        with tempfile.TemporaryDirectory() as work:
            for scenario in sorted((PROJECT / "tests" / "replays").glob("*.json")):
                passed = run_replay(scenario, Path(work)) and passed
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
