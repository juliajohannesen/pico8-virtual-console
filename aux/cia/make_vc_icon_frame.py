"""Maintainer only: extract the official VC icon frame from the Galaga CIA.

Normal packaging uses the checked-in vc-icon-frame.png and does not need the
reference CIA. The transparent 40x40 opening is filled with each game's art.
"""
import argparse
import hashlib
from pathlib import Path
import struct

from PIL import Image


HERE = Path(__file__).parent
EXPECTED_SMDH_SHA256 = "eb587292c6abc2ad7af9f9a7037a5ca59ef3b4caadc3a6791c5c65f333e0aec6"


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def smdh_icon(cia):
    """Read the first content's uncompressed ExeFS icon from a decrypted CIA."""
    ncch = sum((u32(cia, offset) + 63) & ~63 for offset in (0, 8, 12, 16))
    assert cia[ncch + 256:ncch + 260] == b"NCCH"
    exefs = ncch + 512 * u32(cia, ncch + 0x1A0)
    for index in range(10):
        name, offset, length = struct.unpack_from("<8sII", cia, exefs + index * 16)
        if name.rstrip(b"\0") == b"icon":
            start = exefs + 512 + offset
            icon = cia[start:start + length]
            assert icon[:4] == b"SMDH" and len(icon) == 0x36C0
            return icon
    raise ValueError("ExeFS icon not found")


def decode_large_icon(smdh):
    """Decode the 48x48 tiled RGB565 SMDH image without external tools."""
    data = smdh[0x24C0:0x24C0 + 48 * 48 * 2]
    image = Image.new("RGB", (48, 48))
    pixels = image.load()
    position = 0
    for tile_y in range(0, 48, 8):
        for tile_x in range(0, 48, 8):
            for index in range(64):
                x = (index & 1) | ((index >> 1) & 2) | ((index >> 2) & 4)
                y = ((index >> 1) & 1) | ((index >> 2) & 2) | ((index >> 3) & 4)
                value, = struct.unpack_from("<H", data, position)
                position += 2
                r, g, b = (value >> 11) & 31, (value >> 5) & 63, value & 31
                pixels[tile_x + x, tile_y + y] = (
                    (r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))
    return image


def make_frame(source, destination=HERE / "vc-icon-frame.png"):
    smdh = smdh_icon(source.read_bytes())
    digest = hashlib.sha256(smdh).hexdigest()
    if digest != EXPECTED_SMDH_SHA256:
        raise ValueError(f"Expected the supplied Galaga SMDH, got {digest}")
    official = decode_large_icon(smdh)
    frame = Image.new("RGBA", official.size)
    source_pixels = official.load()
    frame_pixels = frame.load()
    for y in range(48):
        for x in range(48):
            if x < 4 or x >= 44 or y < 4 or y >= 44:
                r, g, b = source_pixels[x, y]
                frame_pixels[x, y] = r, g, b, 255
    frame.save(destination)
    return destination


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="supplied decrypted Galaga CIA")
    parser.add_argument("output", type=Path, nargs="?", default=HERE / "vc-icon-frame.png")
    args = parser.parse_args()
    print(make_frame(args.source, args.output))


if __name__ == "__main__":
    main()
