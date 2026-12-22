"""Maintainer only: draw the builder's icon at every size.

The jewel from the PICO-8 logo on black, inside the Virtual Console border.
Each size is drawn on whole pixels instead of being scaled down.

    python3 builder/icons/make_icon.py
"""
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent
FRAME = HERE.parents[1] / "aux/cia/vc-icon-frame.png"
ICO = HERE.parent / "windows/p8vc-builder.ico"
SIZES = (16, 24, 32, 48, 64, 128, 256)

JEWEL = ("..r..",
         ".owp.",
         "ywwwk",
         ".gwl.",
         "..b..")
COLORS = {"w": "#fff1e8", "r": "#ff004d", "o": "#ffa300", "p": "#ffccaa", "y": "#ffec27",
          "k": "#ff77a8", "g": "#00e436", "l": "#83769c", "b": "#29adff"}


def border(size):
    """Stretch the 48-pixel frame, keeping its two bands whole pixels wide."""
    band = max(1, round(size / 24))
    with Image.open(FRAME) as source:
        frame = source.convert("RGBA")
    # (source start, source length, destination start, destination length)
    slices = [(0, 2, 0, band), (2, 2, band, band), (4, 40, 2 * band, size - 4 * band),
              (44, 2, size - 2 * band, band), (46, 2, size - band, band)]
    image = Image.new("RGBA", (size, size))
    for sx, sw, dx, dw in slices:
        for sy, sh, dy, dh in slices:
            part = frame.crop((sx, sy, sx + sw, sy + sh))
            image.paste(part.resize((dw, dh), Image.Resampling.BILINEAR), (dx, dy))
    return image, 2 * band


def draw(size):
    frame, inset = border(size)
    opening = size - 2 * inset
    cells = range(1, int(opening * 0.84) // 5 + 1)
    # Prefer a cell size that centres exactly.
    cell = max(cells, key=lambda n: ((opening - 5 * n) % 2 == 0 and 5 * n >= opening * 0.6, n))
    start = (size - 5 * cell) // 2
    image = Image.new("RGBA", (size, size), "black")
    for y, row in enumerate(JEWEL):
        for x, color in enumerate(row):
            if color != ".":
                image.paste(COLORS[color], (start + x * cell, start + y * cell,
                                            start + (x + 1) * cell, start + (y + 1) * cell))
    return Image.alpha_composite(image, frame)


def main():
    icons = {size: draw(size) for size in SIZES}
    for size, icon in icons.items():
        icon.save(HERE / f"p8vc-builder-{size}.png", optimize=True)
    largest, *rest = sorted(icons.values(), key=lambda icon: -icon.width)
    largest.save(ICO, sizes=[(size, size) for size in SIZES], append_images=rest)


if __name__ == "__main__":
    main()
