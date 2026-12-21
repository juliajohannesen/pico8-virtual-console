"""Prepare a text PICO-8 cart for the runtime using shrinko8.

Resolves #include directives and converts/normalizes the cartridge through
shrinko8's PICO-8 cart reader/writer without minifying the Lua source.
"""
import argparse
import os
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


def ninja_escape(path):
    """Escape a path for a Ninja/Make depfile token."""
    escaped = []
    for char in str(path):
        if char == "$":
            escaped.append("$$")
        elif char in "\\ \t\n#:":
            escaped.append("\\" + char)
        else:
            escaped.append(char)
    return "".join(escaped)


def write_depfile(depfile, target, dependencies):
    """Write target: deps in Ninja depfile format."""
    depfile = Path(depfile)
    depfile.parent.mkdir(parents=True, exist_ok=True)
    line = f"{ninja_escape(target)}: " + " ".join(
        ninja_escape(dependency) for dependency in dependencies
    ) + "\n"
    temporary = depfile.with_name(f".{depfile.name}.tmp-{os.getpid()}")
    try:
        temporary.write_text(line, encoding="utf-8", errors="surrogateescape")
        os.replace(temporary, depfile)
    finally:
        try:
            temporary.unlink()
        except FileNotFoundError:
            pass


def prepare(source, output, debug_source=None, depfile=None):
    source = Path(source)
    output = Path(output)
    raw = source.read_bytes()
    if not re.search(rb"(?m)^__lua__\r?\n", raw):
        raise ValueError("missing __lua__ section")
    dependencies = []
    seen = set()

    def note_include(path):
        normalized = os.path.normpath(str(path))
        if normalized not in seen:
            seen.add(normalized)
            dependencies.append(normalized)

    note_include(source)
    cart = read_cart(str(source), include_notifier=note_include)
    write_cart(str(output), cart, CartFormat.p8)
    if debug_source:
        data = output.read_bytes()
        _, end = lua_bounds(data)
        Path(debug_source).write_bytes(source.name.encode("utf-8") + b"\n" + data[:end])
    if depfile:
        write_depfile(depfile, output, dependencies)


def main(argv=None):
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("source", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--debug-source", type=Path, help="save cart name and source for diagnostics")
    cli.add_argument("--depfile", type=Path, help="write Ninja depfile with transitive #include dependencies")
    args = cli.parse_args(argv)
    try:
        prepare(args.source, args.output, args.debug_source, args.depfile)
    except Exception as error:
        print(f"{args.source}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
