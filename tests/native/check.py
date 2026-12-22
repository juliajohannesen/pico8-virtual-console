"""Check native replays against the seed-1 Lua reference recorded at 2922473.
Starfall's RAM column was updated when drawing colours became persistent.

For a local processed game and a saved phase 0 CSV, append
--compare build/meson/game.p8 build/baseline/game.csv to the normal invocation.
No third-party cartridge or reference data is required by the default tests.
"""
import argparse
import csv
import difflib
from pathlib import Path
import subprocess
import tempfile
import zlib

HERE = Path(__file__).resolve().parent
DEMOS = ('starfall', 'graphics', 'audio', 'stdlib')


def replay(host, cart, ticks=300, errors=()):
    result = subprocess.run([host, 'runtime', cart, str(ticks)], capture_output=True,
                            text=True, timeout=15)
    if errors:
        if result.returncode != 1 or not all(s in result.stderr for s in errors):
            raise SystemExit(f'{cart} unexpected diagnostics\n{result.stderr}')
    elif result.returncode:
        raise SystemExit(f'{cart} exited with {result.returncode}\n{result.stderr}')
    return result.stdout.splitlines()


def compare(host, cart, baseline):
    expected = Path(baseline).read_text().splitlines()
    actual = replay(host, cart)
    if expected != actual:
        raise SystemExit('\n'.join(difflib.unified_diff(expected, actual, str(baseline),
                                                     str(cart), lineterm='')))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('host')
    parser.add_argument('carts', nargs=len(DEMOS))
    parser.add_argument('--compare', nargs=2, metavar=('CART', 'CHECKPOINTS'))
    args = parser.parse_args()
    for name, cart in zip(DEMOS, args.carts):
        compare(args.host, cart, HERE / (name + '.csv'))
    if args.compare:
        compare(args.host, *args.compare)

    replay(args.host, HERE / 'api.p8', 1)
    rows = list(csv.DictReader(replay(args.host, HERE / 'lifecycle.p8', 180)))
    done = f'{zlib.adler32(bytes([0x77]) * 8192):08x}'
    if [r['screen'] for r in rows if int(r['tick']) >= 150] != [done, done]:
        raise SystemExit('Expected run() to restart and stop() to preserve the final frame')
    rows = list(csv.DictReader(replay(args.host, HERE / 'flip.p8', 150)))
    if [r['screen'] for r in rows if int(r['tick']) in (90, 120)] != [f'{zlib.adler32(bytes(8192)):08x}', done]:
        raise SystemExit('Expected flip() to suspend for exactly one frame per call')

    with tempfile.TemporaryDirectory() as tmp:
        bad = Path(tmp) / 'broken.p8'
        bad.write_text('__lua__\nfunction _draw()\n missing()\nend\n')
        replay(args.host, bad, 1, ('broken.p8:3', '> missing()', 'Cart stack'))
        bad.write_text('__lua__\nfunction f()\n flip()\n missing()\nend\nf()\n')
        replay(args.host, bad, 2, ('broken.p8:4', '> missing()', 'Cart stack', '  6  '))
        bad.write_text('__lua__\nyield()\n')
        replay(args.host, bad, 1, ('attempt to yield from outside a coroutine',))
        bad.write_text('__lua__\nx=1\n__gfx__\n123\n')
        replay(args.host, bad, 1, ('gfx row at line 4',))


if __name__ == '__main__':
    main()
