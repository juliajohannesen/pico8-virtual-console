"""Synthetic one-shots exercise menu rendering without a cartridge archive."""
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'aux' / 'ctr'))
import menu_audio as audio


def decode(data):
    return struct.unpack(f'<{len(data)//2}h', data)


# A two-tick pickup and one-tick accent must not ring past their gates.
bank = {7: ([12000]*2048, 32000, 2048, 60), 8: ([-12000]*2048, 16000, 2048, 60)}
pcm = decode(audio.render([(0, 7, 64, 2, .16), (2, 8, 71, 1, .63)], bank))
assert 990 <= len(pcm) <= 1000
assert pcm[300] > 0 and pcm[800] < 0
assert abs(pcm[665]) < abs(pcm[640]) and abs(pcm[-1]) < abs(pcm[-32])

# At twice the playback rate, a Nyquist component would alias to DC.
assert abs(audio.resample([12000, -12000]*32, 32, 2)) < 30
assert abs(audio.resample([1000]*64, 32.5, .9)-1000) < 2
