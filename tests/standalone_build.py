#!/usr/bin/env python3
"""Integration test for the bundled, Meson/Toolbx-free package builder."""

import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import cia_banner


ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / "builder" / "runtime" / "arm" / "p8vc.elf"
STARTUP_CWAV_SHA256 = "6345ffc2fb343cbbfcb480c9f2302e1a4dd2b5a26893c25425eb5cbf07d73a41"


def check_default_cia(temporary, bundled_driver, environment):
    output = temporary / "default build"
    command = [
        sys.executable,
        "-B",
        str(bundled_driver),
        "--mode", "game",
        "--cart", str(ROOT / "carts" / "stdlib.p8"),
        "--build-dir", str(output),
        "--formats", "cia",
        "--title", "Default Test",
        "--publisher", "P8VC",
        "--internal-title", "P8VCDefault",
        "--product-code", "P8VD",
        "--unique-id", "0xF8C75",
        "--no-screen-capture",
    ]
    result = subprocess.run(command, env=environment, text=True, capture_output=True, timeout=90)
    if result.returncode:
        print(result.stdout)
        print(result.stderr, file=sys.stderr)
        raise AssertionError(f"default standalone builder exited with {result.returncode}")

    cia = (output / "p8vc-game.cia").read_bytes()
    models, cwav = cia_banner.extract_banner(cia)
    assert set(models) == {0}, f"default CIA should have no VC plaque: {sorted(models)}"
    assert hashlib.sha256(cwav).hexdigest() == STARTUP_CWAV_SHA256
    cia_banner.check_hover(cwav, cia_banner.check_capture(temporary))
    print("Verified default CIA carries the authentic PICO-8 startup chime")


def main():
    with tempfile.TemporaryDirectory(prefix="p8vc-standalone-test-") as temporary:
        temporary = Path(temporary)
        # Stage the same resource tree used by a packaged application. The
        # driver must not reach back into the source checkout for modules or data.
        resources = temporary / "resources"
        for name in ("compiler", "runtime"):
            shutil.copytree(ROOT / name, resources / name,
                            ignore=shutil.ignore_patterns("__pycache__"))
        (resources / "aux").mkdir(parents=True)
        shutil.copytree(ROOT / "aux" / "cia", resources / "aux" / "cia",
                        ignore=shutil.ignore_patterns("__pycache__"))
        (resources / "builder").mkdir()
        shutil.copytree(ROOT / "builder" / "runtime", resources / "builder" / "runtime")
        shutil.copytree(ROOT / "builder" / "standalone", resources / "builder" / "standalone")
        bundled_driver = resources / "builder" / "standalone" / "build.py"

        output = temporary / "build with spaces"
        empty_path = temporary / "empty-path"
        empty_path.mkdir()
        environment = os.environ.copy()
        environment["PATH"] = str(empty_path)
        command = [
            sys.executable,
            "-B",
            str(bundled_driver),
            "--mode", "game",
            "--cart", str(ROOT / "carts" / "stdlib.p8"),
            "--build-dir", str(output),
            "--formats", "cia", "3dsx",
            "--title", "Standalone Test",
            "--publisher", "P8VC",
            "--internal-title", "P8VCTest",
            "--product-code", "P8VT",
            "--unique-id", "0xF8C74",
            "--vc-candidate",
        ]
        result = subprocess.run(command, env=environment, text=True, capture_output=True, timeout=90)
        if result.returncode:
            print(result.stdout)
            print(result.stderr, file=sys.stderr)
            raise AssertionError(f"standalone builder exited with {result.returncode}")

        cia_path = output / "p8vc-game.cia"
        hbl_path = output / "p8vc-game.3dsx"
        assert cia_path.stat().st_size > 100_000
        assert hbl_path.stat().st_size > 100_000
        cia = cia_path.read_bytes()
        assert hbl_path.read_bytes()[:4] == b"3DSX"

        ncch = sum((cia_banner.u32(cia, offset) + 63) & ~63 for offset in (0, 8, 12, 16))
        assert cia[ncch + 0x100:ncch + 0x104] == b"NCCH"
        assert cia[ncch + 0x18F] & 4, "homebrew NCCH should remain unencrypted"
        assert int.from_bytes(cia[ncch + 0x118:ncch + 0x120], "little") == 0x000400000F8C7400
        assert cia[ncch + 0x150:ncch + 0x15A] == b"CTR-H-P8VT"
        assert cia[ncch + 0x200:ncch + 0x208] == b"P8VCTest"
        smdh = cia_banner.extract_exefs(cia)[b"icon"]
        assert "Standalone Test".encode("utf-16-le") in smdh
        cia_banner.check_icon(cia, ROOT / "aux" / "cia" / "vc-icon-frame.png")

        models, cwav = cia_banner.extract_banner(cia)
        assert set(models) == {0, 10}
        assert len(models[0]) == 167_168
        assert len(models[10]) == 33_152
        cia_banner.inspect_candidate(models[0])
        cia_banner.inspect_locale(models[10])
        assert hashlib.sha256(cwav).hexdigest() == STARTUP_CWAV_SHA256
        cia_banner.check_hover(cwav, cia_banner.check_capture(temporary))

        icons = ROOT / "runtime" / "icons"
        cia_banner.check_menu_icons(cia_banner.extract_cia_romfs(cia), icons)
        cia_banner.check_menu_icons(cia_banner.extract_3dsx_romfs(hbl_path.read_bytes()), icons)

        custom_icons = temporary / "custom-icons"
        custom_icons.mkdir()
        for name in cia_banner.MENU_ICON_NAMES:
            data = bytearray((icons / name).read_bytes())
            data[0] ^= 0x5A
            (custom_icons / name).write_bytes(data)
        custom_output = temporary / "custom build"
        custom_command = [
            sys.executable,
            "-B",
            str(bundled_driver),
            "--mode", "game",
            "--cart", str(ROOT / "carts" / "stdlib.p8"),
            "--build-dir", str(custom_output),
            "--formats", "cia", "3dsx",
            "--menu-icons", str(custom_icons),
            "--no-screen-capture",
        ]
        custom_result = subprocess.run(
            custom_command, env=environment, text=True, capture_output=True, timeout=90
        )
        if custom_result.returncode:
            print(custom_result.stdout)
            print(custom_result.stderr, file=sys.stderr)
            raise AssertionError(f"custom menu icon build exited with {custom_result.returncode}")
        custom_cia = (custom_output / "p8vc-game.cia").read_bytes()
        custom_hbl = (custom_output / "p8vc-game.3dsx").read_bytes()
        cia_banner.check_menu_icons(cia_banner.extract_cia_romfs(custom_cia), custom_icons)
        cia_banner.check_menu_icons(cia_banner.extract_3dsx_romfs(custom_hbl), custom_icons)

        incomplete_icons = temporary / "incomplete-icons"
        incomplete_icons.mkdir()
        for name in cia_banner.MENU_ICON_NAMES[:-1]:
            shutil.copy2(custom_icons / name, incomplete_icons / name)
        missing = subprocess.run([
            sys.executable,
            "-B",
            str(bundled_driver),
            "--mode", "game",
            "--cart", str(ROOT / "carts" / "stdlib.p8"),
            "--build-dir", str(temporary / "missing-icons-build"),
            "--formats", "3dsx",
            "--menu-icons", str(incomplete_icons),
            "--no-screen-capture",
        ], env=environment, text=True, capture_output=True, timeout=90)
        assert missing.returncode != 0, "custom menu icon set with a missing file should fail"
        assert "icon_save_00.bclim" in missing.stderr, missing.stderr

        check_default_cia(temporary, bundled_driver, environment)

        # Last use of the shared bundle: this deliberately breaks it.
        (resources / "runtime" / "icons" / "icon_reset_00.bclim").unlink()
        broken = subprocess.run([
            sys.executable,
            "-B",
            str(bundled_driver),
            "--mode", "game",
            "--cart", str(ROOT / "carts" / "stdlib.p8"),
            "--build-dir", str(temporary / "broken-bundle-build"),
            "--formats", "3dsx",
            "--no-screen-capture",
        ], env=environment, text=True, capture_output=True, timeout=90)
        assert broken.returncode != 0, "a bundle missing a default menu icon should fail"
        assert "icon_reset_00.bclim" in broken.stderr, broken.stderr

        manifest = json.loads((output / "p8vc-standalone.json").read_text(encoding="utf-8"))
        assert manifest["engine"] == "standalone"
        assert manifest["artifacts"] == ["p8vc-game.cia", "p8vc-game.3dsx"]
        assert manifest["runtime_sha256"] == hashlib.sha256(RUNTIME.read_bytes()).hexdigest()
        assert not list(output.glob(".standalone-*")), "temporary staging directory was not cleaned"

        print(f"Standalone CIA: {len(cia)} bytes; 3DSX: {hbl_path.stat().st_size} bytes")
        print("Verified with no Meson, Ninja, Toolbx, or other executables in PATH")
        check_png_cart_build(temporary)
        print("Verified SMDH title, official VC icon frame, CGFX slots, authentic CWAV, "
              "and default/custom menu icons in both formats")
    return 0


def check_png_cart_build(temporary):
    """Build a CIA/3DSX from a generated PNG cart and check its label icon."""
    resources = temporary / "png-resources"
    for name in ("compiler", "runtime"):
        shutil.copytree(ROOT / name, resources / name,
                        ignore=shutil.ignore_patterns("__pycache__"))
    (resources / "aux").mkdir(parents=True)
    shutil.copytree(ROOT / "aux" / "cia", resources / "aux" / "cia",
                    ignore=shutil.ignore_patterns("__pycache__"))
    (resources / "builder").mkdir()
    shutil.copytree(ROOT / "builder" / "runtime", resources / "builder" / "runtime")
    shutil.copytree(ROOT / "builder" / "standalone", resources / "builder" / "standalone")
    bundled_driver = resources / "builder" / "standalone" / "build.py"

    sys.path.insert(0, str(ROOT / "compiler" / "shrinko8"))
    from media_utils import Image, PixelFormat
    from pico_cart import CartFormat, MultidimArray, Point, read_cart, write_cart

    cart = read_cart(str(ROOT / "carts" / "stdlib.p8"), CartFormat.p8)
    label = MultidimArray(Point(128, 128), 0)
    for y in range(128):
        for x in range(128):
            label[x, y] = 8 if (x // 16 + y // 16) % 2 == 0 else 7
    cart.label = label
    cart.meta["title"] = []  # The PNG writer would need its optional font asset.
    template = temporary / "png-cart-template.png"
    Image.create(160, 205, PixelFormat.rgba8).save(str(template))
    png_cart = temporary / "png cart.p8.png"
    write_cart(str(png_cart), cart, CartFormat.png, template_image=str(template))

    output = temporary / "build png"
    command = [
        sys.executable,
        "-B",
        str(bundled_driver),
        "--mode", "game",
        "--cart", str(png_cart),
        "--build-dir", str(output),
        "--formats", "cia", "3dsx",
        "--title", "PNG Cart Test",
        "--publisher", "P8VC",
        "--internal-title", "P8VCPngT",
        "--product-code", "P8VP",
        "--unique-id", "0xF8C75",
        "--no-screen-capture",
    ]
    result = subprocess.run(command, text=True, capture_output=True, timeout=90)
    if result.returncode:
        print(result.stdout)
        print(result.stderr, file=sys.stderr)
        raise AssertionError(f"standalone PNG builder exited with {result.returncode}")

    cia_path = output / "p8vc-game.cia"
    hbl_path = output / "p8vc-game.3dsx"
    assert cia_path.stat().st_size > 100_000
    assert hbl_path.read_bytes()[:4] == b"3DSX"
    cia = cia_path.read_bytes()
    smdh = cia_banner.extract_exefs(cia)[b"icon"]
    assert "PNG Cart Test".encode("utf-16-le") in smdh

    # The PNG cart's label must supply the 40x40 icon content opening.
    sys.path.insert(0, str(ROOT / "aux" / "cia"))
    import presentation
    expected_icon = presentation.render_final_icon(presentation.cart_label_art(cart)).convert("RGB")
    import struct
    for y in range(48):
        for x in range(48):
            tile = (y // 8 * 6 + x // 8) * 64
            morton = sum((((x >> bit) & 1) + 2 * ((y >> bit) & 1)) << (2 * bit)
                         for bit in range(3))
            actual, = struct.unpack_from("<H", smdh, 0x24C0 + 2 * (tile + morton))
            r, g, b = expected_icon.getpixel((x, y))
            expected = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
            assert actual == expected, f"PNG cart label icon mismatch at {x},{y}"
    print(f"PNG cartridge CIA: {len(cia)} bytes; 3DSX: {hbl_path.stat().st_size} bytes")
    print("Verified PNG cartridge conversion and label-derived HOME Menu icon")


if __name__ == "__main__":
    raise SystemExit(main())
