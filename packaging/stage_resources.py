#!/usr/bin/env python3
"""Stage the read-only resource tree that a packaged P8VC Builder ships.

The layout mirrors the source checkout because builder/standalone/build.py
locates the preprocessor, artwork generator and runtime relative to itself:

    <dest>/builder/standalone/build.py
    <dest>/builder/runtime/arm/...
    <dest>/builder/runtime/tools/<host>/...   (from --tools)
    <dest>/compiler/...  <dest>/aux/cia/...  <dest>/runtime/...  <dest>/carts/...

Only files tracked by Git are copied, so caches and scratch files never ship.
"""

import argparse
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
TRACKED_PREFIXES = (
    "builder/standalone/build.py",
    "builder/standalone/cart_info.py",
    "builder/runtime/arm/",
    "compiler/",
    "aux/cia/",
    "runtime/",
    "carts/",
)
EXCLUDED = {
    # Meson-only packaging script; the standalone driver replaces it.
    "aux/cia/build.sh",
}


def tracked_files():
    listing = subprocess.run(
        ["git", "-C", str(ROOT), "ls-files", "-z", "--", *TRACKED_PREFIXES],
        check=True, capture_output=True,
    ).stdout.decode()
    return sorted(path for path in listing.split("\0") if path and path not in EXCLUDED)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--dest", required=True, type=Path, help="resource directory to create")
    parser.add_argument("--host", required=True, help="tool directory name, e.g. linux-x86_64")
    parser.add_argument("--tools", required=True, type=Path,
                        help="directory holding makerom, bannertool, 3dsxtool and screen-capture")
    args = parser.parse_args()

    dest = args.dest.resolve()
    if dest.exists():
        shutil.rmtree(dest)
    for relative in tracked_files():
        target = dest / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / relative, target)

    tools = dest / "builder" / "runtime" / "tools" / args.host
    shutil.copytree(args.tools, tools)
    suffix = ".exe" if args.host.startswith("windows") else ""
    for name in ("makerom", "bannertool", "3dsxtool"):
        if not (tools / (name + suffix)).is_file():
            sys.exit(f"stage_resources: missing required tool {name + suffix} in {args.tools}")
    print(f"staged {sum(1 for p in dest.rglob('*') if p.is_file())} files into {dest}")


if __name__ == "__main__":
    main()
