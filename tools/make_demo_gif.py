#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Render the README animation from the Host simulator.

Runs tests/replays/demo_tour.json headless for increasing frame counts, keeps
each build-host/frame.png and writes docs/demo.gif plus docs/screenshot.png.
Run from the application directory inside an esp-mosaico-vibe workspace, with
the Python environment used for mosaico.py (Pillow is required).
"""

import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image

PROJECT = Path(__file__).resolve().parent.parent
WORKSPACE_CLI = PROJECT.parent.parent / "mosaico.py"
SCENARIO = PROJECT / "tests" / "replays" / "demo_tour.json"
FIRST, LAST, STEP = 3, 114, 3
SCREENSHOT_FRAME = 24
GIF_SIZE = 360
FRAME_MS = 100


def render(frames: int, destination: Path) -> None:
    command = [sys.executable, str(WORKSPACE_CLI), "game", "sim", "--project", str(PROJECT)]
    command += ["--headless", "--frames", str(frames), "--scenario", str(SCENARIO)]
    subprocess.run(command, check=True, stdout=subprocess.DEVNULL)
    shutil.copyfile(PROJECT / "build-host" / "frame.png", destination)


def main() -> int:
    docs = PROJECT / "docs"
    docs.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory() as work:
        images = []
        for frames in range(FIRST, LAST + 1, STEP):
            path = Path(work) / f"frame_{frames:04d}.png"
            render(frames, path)
            if frames == SCREENSHOT_FRAME:
                shutil.copyfile(path, docs / "screenshot.png")
            image = Image.open(path).convert("RGB").resize((GIF_SIZE, GIF_SIZE), Image.LANCZOS)
            images.append(image.quantize(colors=128, method=Image.MAXCOVERAGE))
        images[0].save(
            docs / "demo.gif", save_all=True, append_images=images[1:], duration=FRAME_MS, loop=0, optimize=True
        )
    print(f"wrote {docs / 'demo.gif'} ({len(images)} frames) and {docs / 'screenshot.png'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
