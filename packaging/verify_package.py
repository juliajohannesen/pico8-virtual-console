#!/usr/bin/env python3
"""Check a CIA/3DSX pair produced by a packaged P8VC Builder.

Applies the same structural checks as tests/standalone_build.py to artifacts
built by the AppImage or the Windows executable in batch mode
(`--format both --build`), so packaging regressions surface without
an emulator.

    python3 packaging/verify_package.py OUTPUT_DIR --title Orrery --internal-title Orrery \\
        --product-code ORRE --unique-id 0xF8CAF
"""

import argparse
import hashlib
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))

import cia_banner  # noqa: E402

STARTUP_CWAV_SHA256 = "6345ffc2fb343cbbfcb480c9f2302e1a4dd2b5a26893c25425eb5cbf07d73a41"


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("output", type=Path, help="export directory holding <title>.cia/.3dsx")
    parser.add_argument("--title", required=True)
    parser.add_argument("--product-code", default="P8VG")
    parser.add_argument("--internal-title", default="P8VCGame")
    parser.add_argument("--unique-id", type=lambda text: int(text, 0), default=0xF8C73)
    args = parser.parse_args()

    cia_path = args.output / f"{args.title}.cia"
    hbl_path = args.output / f"{args.title}.3dsx"
    cia = cia_path.read_bytes()
    hbl = hbl_path.read_bytes()
    assert len(cia) > 100_000 and len(hbl) > 100_000, "packages are implausibly small"
    assert hbl[:4] == b"3DSX", "3DSX magic missing"

    ncch = sum((cia_banner.u32(cia, offset) + 63) & ~63 for offset in (0, 8, 12, 16))
    assert cia[ncch + 0x100:ncch + 0x104] == b"NCCH", "NCCH header missing"
    assert cia[ncch + 0x18F] & 4, "homebrew NCCH should remain unencrypted"
    title_id = int.from_bytes(cia[ncch + 0x118:ncch + 0x120], "little")
    assert title_id == 0x0004000000000000 | (args.unique_id << 8), f"unexpected title ID {title_id:016X}"
    assert cia[ncch + 0x150:ncch + 0x15A] == f"CTR-H-{args.product_code}".encode()
    assert cia[ncch + 0x200:ncch + 0x200 + len(args.internal_title)] == args.internal_title.encode()

    cia_banner.check_memory_mappings(cia)

    smdh = cia_banner.extract_exefs(cia)[b"icon"]
    assert args.title.encode("utf-16-le") in smdh, "SMDH title missing"
    cia_banner.check_icon(cia, ROOT / "aux" / "cia" / "vc-icon-frame.png")

    models, cwav = cia_banner.extract_banner(cia)
    assert set(models) == {0, 10}, f"unexpected CGFX slots {sorted(models)}"
    cia_banner.inspect_candidate(models[0])
    cia_banner.inspect_locale(models[10])
    assert hashlib.sha256(cwav).hexdigest() == STARTUP_CWAV_SHA256, "startup CWAV differs"

    icons = ROOT / "runtime" / "icons"
    cia_banner.check_menu_icons(cia_banner.extract_cia_romfs(cia), icons)
    cia_banner.check_menu_icons(cia_banner.extract_3dsx_romfs(hbl), icons)

    print(f"{cia_path.name}: {len(cia)} bytes, sha256 {hashlib.sha256(cia).hexdigest()}")
    print(f"{hbl_path.name}: {len(hbl)} bytes, sha256 {hashlib.sha256(hbl).hexdigest()}")
    print("Verified NCCH identity, memory mappings, SMDH title, official VC icon frame, VC CGFX slots, "
          "startup CWAV and bundled menu icons")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
