#!/usr/bin/env python3
"""Cross-compile screen-capture.exe from a configured MinGW Meson build dir.

The root project declares screen-capture and z8lua as build-machine targets,
so a cross build would compile them for Linux. This reuses Meson's own source
lists (via introspection) and compiles them for Windows instead, keeping the
source list in one place.

    build_screen_capture.py BUILD_DIR OUTPUT_EXE
"""

import json
from pathlib import Path
import subprocess
import sys
import tempfile

CXX = "x86_64-w64-mingw32-g++"


def main():
    build, output = Path(sys.argv[1]), Path(sys.argv[2])
    targets = json.loads(subprocess.run(
        ["meson", "introspect", "--targets", str(build)],
        check=True, capture_output=True, text=True,
    ).stdout)
    by_name = {target["name"]: target for target in targets}
    objects = []
    temporary = tempfile.TemporaryDirectory(prefix="screen-capture-obj-")
    work = Path(temporary.name)
    for name in ("z8lua", "screen-capture"):
        for group in by_name[name]["target_sources"]:
            if group.get("language") != "cpp":
                continue
            includes = [flag for flag in group["parameters"] if flag.startswith("-I")]
            for index, source in enumerate(group["sources"]):
                obj = work / f"{name}-{index}-{Path(source).stem}.o"
                subprocess.run([CXX, "-std=c++17", "-O2", "-DNDEBUG", "-w", *includes,
                                "-c", source, "-o", str(obj)], check=True)
                objects.append(str(obj))
    subprocess.run([CXX, "-static", "-s", "-o", str(output), *objects], check=True)
    temporary.cleanup()
    print(f"built {output} from {len(objects)} objects")


if __name__ == "__main__":
    main()
