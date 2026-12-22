#!/usr/bin/env python3
"""Build P8VC packages from a prebuilt ARM runtime, without Meson or Toolbx.

The desktop application invokes this file with its bundled Python runtime. It
is also directly usable from a source checkout for development and tests.
Only the selected output formats require their corresponding packaging tools.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shlex
import shutil
import subprocess
import sys
import tempfile

SOURCE_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(SOURCE_ROOT / "compiler"))
sys.path.insert(0, str(SOURCE_ROOT / "aux" / "cia"))

import p8 as cart_compiler  # noqa: E402
import metadata as cia_metadata  # noqa: E402
import presentation as home  # noqa: E402
import icon as cia_icon  # noqa: E402


class StandaloneBuildError(RuntimeError):
    pass


def progress(step):
    print(f"P8VC_PROGRESS standalone.{step}", flush=True)


def run(command, cwd=None):
    printable = shlex.join(os.fspath(part) for part in command)
    print(f"  + {printable}", flush=True)
    try:
        subprocess.run([os.fspath(part) for part in command], cwd=cwd, check=True)
    except FileNotFoundError as error:
        raise StandaloneBuildError(f"required program was not found: {command[0]}") from error
    except subprocess.CalledProcessError as error:
        raise StandaloneBuildError(
            f"{Path(command[0]).name} exited with status {error.returncode}"
        ) from error


def host_tag():
    machine = platform.machine().lower()
    architecture = {
        "amd64": "x86_64",
        "x86_64": "x86_64",
        "arm64": "arm64",
        "aarch64": "arm64",
    }.get(machine, machine)
    if sys.platform.startswith("linux"):
        return f"linux-{architecture}"
    if sys.platform == "darwin":
        return f"macos-{architecture}"
    if os.name == "nt":
        return f"windows-{architecture}"
    return f"{sys.platform}-{architecture}"


def executable(directory, name):
    suffix = ".exe" if os.name == "nt" else ""
    return directory / (name + suffix)


def required_file(path, description):
    path = Path(path)
    if not path.is_file():
        raise StandaloneBuildError(f"missing {description}: {path}")
    return path


def resolve_metadata(args):
    if args.mode == "runtime":
        return cia_metadata.resolve_runtime()
    return cia_metadata.resolve_game(
        game_title=args.title,
        game_publisher=args.publisher,
        game_internal_title=args.internal_title,
        game_product_code=args.product_code,
        game_unique_id=args.unique_id,
    )


def copy_romfs(args, work):
    game = work / "romfs" / "game"
    game.mkdir(parents=True)
    shutil.copy2(work / "game.p8", game / "game.p8")
    shutil.copy2(work / "game.src", game / "game.src")
    for name in ("diagnostics.lua", "stdlib.lua", "environment.lua"):
        shutil.copy2(required_file(SOURCE_ROOT / "runtime" / name, f"runtime module {name}"), game / name)

    icon_dir = Path(args.menu_icons) if args.menu_icons else SOURCE_ROOT / "runtime" / "icons"
    for directory, prefix, names, description in (
        (icon_dir, "icon_", ("resume", "reset", "save"), "menu icon"),
        (args.menu_audio, "menu_", ("open", "move", "accept", "back", "dialog"), "custom runtime asset"),
    ):
        if not directory:
            continue
        source = Path(directory)
        for name in names:
            suffix = "_00.bclim" if prefix == "icon_" else ".pcm"
            filename = f"{prefix}{name}{suffix}"
            shutil.copy2(required_file(source / filename, f"{description} {filename}"), game / filename)


def make_smdh(bannertool, image, presentation, output, long_title=None):
    run([
        bannertool,
        "makesmdh",
        "-s", presentation.short_title,
        "-l", long_title if long_title is not None else presentation.long_title,
        "-p", presentation.publisher,
        "-i", image,
        "-o", output,
    ])


def package_cia(args, tools, presentation, work, output):
    progress("cia.icon")
    icon_path = work / "game-custom-icon.png" if args.custom_icon else work / "game-icon.png"
    smdh = work / "game.icn"
    make_smdh(tools["bannertool"], icon_path, presentation, smdh)

    progress("cia.banner")
    banner = work / "game.bnr"
    startup_chime = required_file(
        SOURCE_ROOT / "aux" / "cia" / "pico8-startup.wav", "PICO-8 startup chime"
    )
    command = [tools["bannertool"], "makebanner", "-ci", work / "game-banner.cgfx"]
    if args.vc_candidate:
        command += ["-ueci", work / "game-banner-ue.cgfx"]
    command += ["-a", startup_chime, "-o", banner]
    run(command)

    progress("cia.makerom")
    temporary_output = work / "package.cia"
    run([
        tools["makerom"],
        "-f", "cia",
        "-rsf", work / "title.rsf",
        "-elf", work / "runtime.elf",
        "-icon", smdh,
        "-banner", banner,
        "-o", temporary_output,
    ], cwd=work)
    if not temporary_output.is_file() or temporary_output.stat().st_size == 0:
        raise StandaloneBuildError("makerom did not produce a CIA")
    os.replace(temporary_output, output)


def package_3dsx(tools, presentation, work, output):
    progress("3dsx.smdh")
    smdh = work / "homebrew.smdh"
    make_smdh(
        tools["bannertool"],
        work / "homebrew-icon.png",
        presentation,
        smdh,
        long_title="PICO-8 Virtual Console",
    )
    progress("3dsx.pack")
    temporary_output = work / "package.3dsx"
    run([
        tools["3dsxtool"],
        work / "runtime.elf",
        temporary_output,
        f"--smdh={smdh}",
        f"--romfs={work / 'romfs'}",
    ])
    if not temporary_output.is_file() or temporary_output.stat().st_size == 0:
        raise StandaloneBuildError("3dsxtool did not produce a 3DSX")
    os.replace(temporary_output, output)


def build(args):
    args.formats = sorted(set(args.formats))
    if not args.formats:
        raise StandaloneBuildError("no output format selected")
    metadata = resolve_metadata(args)
    runtime_root = Path(args.runtime_root).resolve() if args.runtime_root else SOURCE_ROOT / "builder" / "runtime"
    tool_dir = Path(args.tool_dir).resolve() if args.tool_dir else runtime_root / "tools" / host_tag()

    if home.Image is None:
        raise StandaloneBuildError("Pillow is missing from the standalone Python environment")
    required_file(SOURCE_ROOT / "aux" / "cia" / "title.rsf.in", "CIA RSF template")
    required_file(runtime_root / "arm" / "p8vc.elf", "prebuilt ARM runtime")
    required_file(runtime_root / "arm" / "p8vc-icon.png", "prebuilt Homebrew Launcher icon")
    tools = {}
    for name in ("bannertool", "3dsxtool", "makerom"):
        environment = os.environ.get(f"P8VC_{name.upper()}")
        candidate = Path(environment) if environment else executable(tool_dir, name)
        tools[name] = candidate.resolve()
    required_file(tools["bannertool"], "bundled bannertool")
    if "cia" in args.formats:
        required_file(tools["makerom"], "bundled makerom")
    if "3dsx" in args.formats:
        required_file(tools["3dsxtool"], "bundled 3dsxtool")

    cart = Path(args.cart).resolve()
    required_file(cart, "input cartridge")
    build_dir = Path(args.build_dir).resolve()
    build_dir.mkdir(parents=True, exist_ok=True)
    stem = "p8vc-game" if args.mode == "game" else "p8vc-runtime"

    with tempfile.TemporaryDirectory(prefix=".standalone-", dir=build_dir) as temporary:
        work = Path(temporary)
        progress("prepare-cart")
        cart_compiler.prepare(cart, work / "game.p8", debug_source=work / "game.src")
        shutil.copy2(runtime_root / "arm" / "p8vc.elf", work / "runtime.elf")
        shutil.copy2(runtime_root / "arm" / "p8vc-icon.png", work / "homebrew-icon.png")
        copy_romfs(args, work)

        progress("capture-screen")
        capture_override = os.environ.get("P8VC_SCREEN_CAPTURE")
        capture = Path(capture_override).resolve() if capture_override else executable(tool_dir, "screen-capture")
        screen = work / "game-screen.raw"
        if args.no_screen_capture:
            print("  Screen capture disabled; using cartridge label or standby artwork.", flush=True)
        elif capture.is_file():
            run([capture, SOURCE_ROOT / "runtime", work / "game.p8", "60", screen])
        else:
            print(f"  Screen capture helper unavailable ({capture}); using label/standby artwork.", flush=True)

        progress("presentation")
        presentation = home.generate(
            cart_path=work / "game.p8",
            output=work / "game",
            screen=screen if screen.is_file() else None,
            vc_candidate=args.vc_candidate,
            profile=args.mode,
            title=metadata.display_title,
            publisher=metadata.publisher,
        )
        if args.custom_icon:
            cia_icon.normalize_icon(Path(args.custom_icon).resolve(), work / "game-custom-icon.png")
        cia_metadata.write_rsf(SOURCE_ROOT / "aux" / "cia" / "title.rsf.in", work / "title.rsf", metadata)

        progress("package")
        outputs = []
        if "cia" in args.formats:
            output = build_dir / f"{stem}.cia"
            package_cia(args, tools, presentation, work, output)
            outputs.append(output)
        if "3dsx" in args.formats:
            output = build_dir / f"{stem}.3dsx"
            package_3dsx(tools, presentation, work, output)
            outputs.append(output)

    manifest = {
        "format": 1,
        "engine": "standalone",
        "mode": args.mode,
        "cartridge": str(cart),
        "artifacts": [path.name for path in outputs],
        "runtime_sha256": hashlib.sha256((runtime_root / "arm" / "p8vc.elf").read_bytes()).hexdigest(),
        "host_tools": host_tag(),
    }
    temporary_manifest = build_dir / ".p8vc-standalone.json.tmp"
    temporary_manifest.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    os.replace(temporary_manifest, build_dir / "p8vc-standalone.json")
    progress("complete")
    for output in outputs:
        print(f"P8VC_ARTIFACT {output} {output.stat().st_size}", flush=True)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("game", "runtime"), default="game")
    parser.add_argument("--cart", required=True)
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--formats", nargs="+", choices=("cia", "3dsx"), required=True)
    parser.add_argument("--title", default="P8VC Game")
    parser.add_argument("--publisher", default="P8VC")
    parser.add_argument("--internal-title", default="P8VCGame")
    parser.add_argument("--product-code", default="P8VG")
    parser.add_argument("--unique-id", default="0xF8C73")
    parser.add_argument("--custom-icon", default="")
    parser.add_argument("--menu-icons", default="",
                        help="directory of LA4 BCLIM menu icons (default: bundled runtime/icons)")
    parser.add_argument("--menu-audio", default="")
    parser.add_argument("--vc-candidate", action="store_true")
    parser.add_argument("--runtime-root", default="")
    parser.add_argument("--tool-dir", default="")
    parser.add_argument("--no-screen-capture", action="store_true")
    args = parser.parse_args(argv)
    try:
        build(args)
    except KeyboardInterrupt:
        print("standalone: interrupted", file=sys.stderr)
        return 130
    except Exception as error:
        print(f"standalone: error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
