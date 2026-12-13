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
import hashlib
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
    "test_pad_link_host": [
        "tests/test_pad_link_host.c",
        "components/app_pad_link/pad_link_host.c",
    ],
    "test_pad_rx": [
        "tests/test_pad_rx.c",
        "components/pad_rx/pad_rx_core.c",
        "components/app_pad/pad_packet.c",
    ],
    "test_pad_rx_host": [
        "tests/test_pad_rx_host.c",
        "components/pad_rx/pad_rx_host.c",
        "components/pad_rx/pad_rx_core.c",
        "components/app_pad/pad_packet.c",
    ],
}
# Packet scripts for the pad_rx Host stand-in, and whether test_pad_rx_host
# must pass with each (a failing slot assertion must stop the run).
PAD_RX_SCRIPTS = {
    "tests/pad_rx_scripts/join_and_play.txt": True,
    "tests/pad_rx_scripts/wrong_player.txt": False,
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
            if name == "test_pad_rx_host":
                passed = run_pad_rx_scripts(binary) and passed
            else:
                passed = subprocess.run([str(binary)]).returncode == 0 and passed
    return passed


def run_pad_rx_scripts(binary: Path) -> bool:
    passed = True
    for script, should_pass in PAD_RX_SCRIPTS.items():
        env = dict(os.environ, PAD_RX_SCRIPT=str(PROJECT / script))
        result = subprocess.run([str(binary)], env=env, capture_output=True, text=True)
        if should_pass:
            ok = result.returncode == 0
        else:
            ok = result.returncode != 0 and "expected player" in result.stderr
        if not ok or should_pass:
            sys.stdout.write(result.stdout)
            sys.stderr.write(result.stderr)
        print(f"{'ok  ' if ok else 'FAIL'} {Path(script).name} ({'passes' if should_pass else 'fails as expected'})")
        passed = ok and passed
    return passed


def check_pad_rx_manifest() -> bool:
    """The files games vendor must match components/pad_rx/pad_rx.sha256."""
    manifest = PROJECT / "components" / "pad_rx" / "pad_rx.sha256"
    passed = True
    for line in manifest.read_text(encoding="utf-8").splitlines():
        digest, name = line.split(maxsplit=1)
        actual = hashlib.sha256((PROJECT / name).read_bytes()).hexdigest()
        if actual != digest:
            print(f"FAIL pad_rx.sha256: {name} changed; regenerate the manifest (components/pad_rx/README.md)")
            passed = False
    print(f"{'ok  ' if passed else 'FAIL'} pad_rx.sha256")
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
    passed = check_pad_rx_manifest() and passed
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
