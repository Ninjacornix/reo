#!/usr/bin/env python3
"""Launch the local x86-64 Linux development build through Vulkan on X11."""

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
# Record keys written by tools/linux/build.py and the ELF in each extracted disc.
GAMES = {
    "file1": (("executable", "data", "iso"), "SLUS_207.65"),
    "file2": (("file2Executable", "file2Data", "file2Iso"), "SLUS_209.84"),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build-linux")
    parser.add_argument("--game", choices=("file1", "file2"), default="file1")
    parser.add_argument("--route", choices=("title", "main-menu", "scenario", "character", "gameplay"),
                        help="Optional development-only automatic controller route")
    args = parser.parse_args()
    if not sys.platform.startswith("linux"):
        parser.error("This launcher requires Linux")
    if not os.environ.get("DISPLAY"):
        parser.error("The game window and its Vulkan swapchain use X11; run it in an X11 or Xwayland session")
    record = json.loads((args.build.resolve() / "linux-build.json").read_text())
    keys, name = GAMES[args.game]
    if keys[0] not in record:
        parser.error(f"No {args.game} build recorded; run tools/linux/build.py --game {args.game}")
    executable, disc, iso = (Path(record[key]) for key in keys)
    for path in (executable, disc / name, iso):
        if not path.is_file():
            raise FileNotFoundError(path)
    home = Path(os.environ.get("XDG_DATA_HOME", str(Path.home() / ".local/share"))) / "OutbreakRecomp"
    home.mkdir(parents=True, exist_ok=True)
    card = home / "memory-cards/default/data"
    card.mkdir(parents=True, exist_ok=True)
    environment = dict(os.environ)
    defaults = {
        "REO_ISO": str(iso),
        "REO_MC0_ROOT": str(card), "REO_MC1_ROOT": ":none:",
        "REO_NATURAL": "1", "REO_TURBO": "1", "REO_GS_BACKEND": "parallel",
        "REO_GS_THREAD": "1", "REO_GS_GPU_PRESENT": "1", "REO_GS_DISPATCH_PACE": "2",
        "REO_GS_SPRITE_DEPTH_PARALLEL": "1", "REO_VIF1_GPU_RESIDENT": "0",
        "REO_VIF1_ASYNC": "1", "REO_INTERNAL_RESOLUTION": "1", "REO_DEBUG_PANEL": "0",
        "REO_POST_AA": "none", "REO_GPU_MOVIE": "0",
    }
    for key, value in defaults.items():
        environment.setdefault(key, value)
    if args.route:
        environment["REO_TEST_ROUTE"] = args.route
    # Saves and runtime output are outside the replaceable build directory.
    return subprocess.call([str(executable), "--game", args.game, "--elf", str(disc / name),
                            "--data", str(disc)], cwd=home, env=environment)


if __name__ == "__main__":
    raise SystemExit(main())
