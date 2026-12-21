"""Prepare a text PICO-8 cart for the runtime using shrinko8.

Resolves #include directives and converts/normalizes the cartridge through
shrinko8's PICO-8 cart reader/writer without minifying the Lua source.
"""
import argparse
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / "shrinko8"))

from pico_cart import CartFormat, read_cart, write_cart  # noqa: E402


def lua_bounds(data):
    header = re.search(rb"(?m)^__lua__\r?\n", data)
    if not header:
        raise ValueError("missing __lua__ section")
    start = header.end()
    section = re.compile(rb"(?m)^__\w+__\r?$").search(data, start)
    end = section.start() if section else len(data)
    return start, end


def prepare(source, output, debug_source=None):
    source = Path(source)
    output = Path(output)
    raw = source.read_bytes()
    if not re.search(rb"(?m)^__lua__\r?\n", raw):
        raise ValueError("missing __lua__ section")
    cart = read_cart(str(source))
    write_cart(str(output), cart, CartFormat.p8)
    if debug_source:
        data = output.read_bytes()
        _, end = lua_bounds(data)
        Path(debug_source).write_bytes(source.name.encode("utf-8") + b"\n" + data[:end])


def main(argv=None):
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("source", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--debug-source", type=Path, help="save cart name and source for diagnostics")
    args = cli.parse_args(argv)
    try:
        prepare(args.source, args.output, args.debug_source)
    except Exception as error:
        print(f"{args.source}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
