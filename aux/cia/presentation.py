"""Generate a CIA's HOME Menu icon, banner and SMDH text from a text cart."""
import argparse
from dataclasses import asdict, dataclass
import json
from pathlib import Path
import sys

if __package__:
    from . import banner as scene
else:
    import banner as scene

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "compiler" / "shrinko8"))
from pico_cart import CartFormat, read_cart
from pico_defs import from_p8str, k_palette, mem_sprite_addr

try:
    from PIL import Image, ImageChops, ImageDraw, ImageEnhance, ImageFilter, ImageStat
except ImportError:  # Metadata generation still works without Pillow.
    Image = ImageChops = ImageDraw = ImageEnhance = ImageFilter = ImageStat = None


PROFILES = {"game": "P8VC Game", "runtime": "P8VC Starfall"}
# Raw captures and __label__ art can address all 32 palette colors; the
# hardware/standby artwork uses the first 16 hardware colors (P8).
PALETTE = [tuple(color)[:3] for color in k_palette]
P8 = PALETTE[:16]


def _require_pillow():
    if Image is None:
        raise RuntimeError("Pillow is required to render HOME Menu artwork")


def clean(text):
    return " ".join("".join(c if c.isprintable() else " " for c in text).split())


def cart_title(cart):
    # The second comment is conventionally a byline.
    return clean(from_p8str(cart.title).partition("\n")[0])


def smdh_field(text, capacity):
    # Reserve the terminator and discard a trailing partial surrogate pair.
    return text.encode("utf-16-le")[:2 * (capacity - 1)].decode("utf-16-le", "ignore")


@dataclass(frozen=True)
class Presentation:
    short_title: str
    long_title: str
    publisher: str
    display_title: str

    @classmethod
    def from_cart(cls, cart, profile="game", title="", publisher="P8VC", display_title=""):
        override = clean(title)
        name = override or PROFILES[profile]
        caption = clean(display_title) or override or cart_title(cart) or name
        return cls(smdh_field(name, 64), smdh_field(name, 128),
                   smdh_field(clean(publisher) or "P8VC", 64), caption)


def lerp_c(c1, c2, t):
    t = max(0.0, min(1.0, t))
    return tuple(int(round(c1[i] + (c2[i] - c1[i]) * t)) for i in range(len(c1)))


def make_multi_vgrad(size, stops):
    w, h = size
    im = Image.new("RGBA", (1, h))
    px = []
    for y in range(h):
        t = y / max(1, h - 1)
        col = stops[-1][1]
        for i in range(len(stops) - 1):
            t0, c0 = stops[i]
            t1, c1 = stops[i + 1]
            if t0 <= t <= t1:
                col = lerp_c(c0, c1, (t - t0) / max(1e-6, t1 - t0))
                break
        px.append(col)
    im.putdata(px)
    return im.resize((w, h), Image.Resampling.BILINEAR)


def composite_masked(dst, fill_img, mask):
    layer = fill_img.copy()
    layer.putalpha(ImageChops.multiply(layer.getchannel("A"), mask))
    dst.alpha_composite(layer)


def crisp_pixel_downsample(img_rgb, size):
    """
    Downsample 128x128 PICO-8 art to (w, h) preserving thin 1px bright strokes on dark backgrounds!
    - Normal/bright scenes: clean BOX + tiny contrast boost (1.06x).
    - Sparse dark scenes (mean luma < 36, e.g. Celeste title screen):
      blend BOX with a gentle peak-preserving MaxFilter pre-pass + subtle non-zero gamma lift
      so pure black (0,0,0) stays pure black while 1px white/blue logos & stars stay razor-bright!
    """
    w, h = size
    rgb = img_rgb.convert("RGB")
    mean_luma = ImageStat.Stat(rgb.convert("L")).mean[0]
    box_res = rgb.resize((w, h), Image.Resampling.BOX)

    if mean_luma < 36.0:
        # Preserve thin 1px luminous strokes against pure black!
        # Take max over 2x2/3x3 neighborhood at reduced weight so strokes stay sharp & bright
        peak = rgb.filter(ImageFilter.MaxFilter(3)).resize((w, h), Image.Resampling.BOX)
        # Weight slightly higher at icon size (32x32 = 4x shrink) than CRT (64x56 = 2x shrink)
        blend_w = 0.42 if w <= 36 else 0.28
        blended = Image.blend(box_res, peak, blend_w)
        # Non-zero gamma lift keeps pure black at 0 while brightening dark-gray subpixel text cleanly
        lut = [0 if i == 0 else min(255, int(round(((i / 255.0) ** 0.78) * 255))) for i in range(256)]
        blended = blended.point(lut * 3)
        return ImageEnhance.Contrast(blended).enhance(1.08)
    return ImageEnhance.Contrast(box_res).enhance(1.06)


def render_final_icon(art_img):
    S = 192
    im = Image.new("RGBA", (S, S), (32, 36, 48, 255))

    sm = Image.new("L", (S, S), 0)
    ImageDraw.Draw(sm).rounded_rectangle((3, 3, S - 4, S - 4), radius=24, fill=255)
    sg = make_multi_vgrad((S, S), [
        (0.0, (250, 247, 242, 255)),
        (0.45, (228, 224, 218, 255)),
        (1.0, (176, 172, 166, 255)),
    ])
    composite_masked(im, sg, sm)

    d = ImageDraw.Draw(im)
    d.rounded_rectangle((7, 7, S - 8, S - 8), radius=20, outline=(255, 254, 250, 228), width=4)
    d.rounded_rectangle((3, 3, S - 4, S - 4), radius=24, outline=(82, 80, 94, 232), width=4)

    # Molded tactile cartridge side grip indents
    for yy in (44, 56, 68):
        d.line((11, yy, 18, yy), fill=(162, 158, 152, 200), width=3)
        d.line((S - 19, yy, S - 12, yy), fill=(162, 158, 152, 200), width=3)

    # UPGRADE: Inlaid dark-slate recessed track seating the 5-color PICO-8 enamel jewel pips!
    d.rounded_rectangle((53, 8, 139, 19), radius=4, fill=(32, 36, 48, 255), outline=(146, 144, 152, 210), width=1)
    for i, col in enumerate((P8[8], P8[9], P8[10], P8[11], P8[12])):
        bx = 58 + i * 15
        d.rectangle((bx, 11, bx + 11, 16), fill=col + (255,))

    # UPGRADE: Sharper molded inner bevel around exact 32x32 artwork window at (8, 6)..(40, 38)
    ax0, ay0, ax1, ay1 = 32, 24, 160, 152
    # Crisp 1px bright catchlight bottom/right + dark molded inner top/left shadow bevel
    d.rounded_rectangle((ax0 - 5, ay0 - 3, ax1 + 7, ay1 + 7), radius=9, fill=(255, 254, 250, 245))
    d.rounded_rectangle((ax0 - 7, ay0 - 7, ax1 + 4, ay1 + 4), radius=9, fill=(34, 38, 52, 255))
    d.rounded_rectangle((ax0 - 3, ay0 - 3, ax1 + 3, ay1 + 3), radius=6, fill=(10, 12, 20, 255))

    # UPGRADE: Deeper high-contrast dark slot grooves between the 9 gleaming gold-brass pins!
    py0, py1 = 160, 180
    px0, px1 = 29, S - 29
    d.rounded_rectangle((px0 - 4, py0 - 2, px1 + 4, py1 + 2), radius=4, fill=(22, 25, 36, 255))
    n = 9
    step = (px1 - px0) / n
    for i in range(n):
        x0 = int(px0 + i * step + 3)
        x1 = int(px0 + (i + 1) * step - 3)
        d.rectangle((x0, py0 + 2, x1, py1 - 2), fill=(226, 174, 48, 255))
        d.rectangle((x0, py0 + 2, x1, py0 + 6), fill=(255, 242, 156, 255))
        d.rectangle((x0, py1 - 4, x1, py1 - 2), fill=(142, 94, 16, 255))

    icon_1x = im.resize((48, 48), Image.Resampling.LANCZOS).convert("RGB")

    # Single-pass luminance-preserving 4:1 (128->32) crisp artwork composite!
    scr = crisp_pixel_downsample(art_img, (32, 32)).convert("RGBA")
    ov = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
    od = ImageDraw.Draw(ov)
    od.line((0, 0, 31, 0), fill=(0, 0, 0, 68))
    od.line((0, 0, 0, 31), fill=(0, 0, 0, 48))
    od.line((0, 31, 31, 31), fill=(255, 255, 255, 18))
    scr = Image.alpha_composite(scr, ov)
    m = Image.new("L", (32, 32), 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, 31, 31), radius=1, fill=255)
    icon_1x.paste(scr.convert("RGB"), (8, 6), m)
    return icon_1x


def starfall_emblem(cart):
    art = Image.new("RGB", (32, 32), (16, 24, 52))
    d = ImageDraw.Draw(art)
    d.rectangle((0, 19, 31, 31), P8[1])
    for sx, sy in [(3, 3), (13, 5), (19, 2), (6, 23), (28, 15), (14, 26), (29, 28)]:
        d.point((sx, sy), P8[13])
    for sx, sy in [(5, 5), (28, 24), (10, 28)]:
        d.line((sx - 1, sy, sx + 1, sy), P8[12])
        d.line((sx, sy - 1, sx, sy + 1), P8[7])
    for i, ci in enumerate((8, 9, 10)):
        d.line((10 + i * 3, 13, 23 + i * 3, 0), P8[ci], 3)
    d.rectangle((20, 29, 21, 31), P8[9])
    for sprite, left, top, scale in [(1, 4, 8, 2), (2, 17, 21, 1)]:
        for yy in range(8):
            for xx in range(8):
                ci = cart.rom.get4(mem_sprite_addr(sprite * 8 + xx, yy))
                if ci:
                    px, py = left + xx * scale, top + yy * scale
                    d.rectangle((px, py, px + scale - 1, py + scale - 1), P8[ci])
    return art.resize((128, 128), Image.Resampling.NEAREST)


def standby_screen():
    """Refined 128x128 PICO-8 standby art with soft indigo diamond glow (no blocky black cross!)."""
    _require_pillow()
    im = Image.new("RGBA", (128, 128), (16, 24, 52, 255))
    d = ImageDraw.Draw(im)
    d.rectangle((0, 74, 127, 94), P8[1] + (255,))
    d.rectangle((0, 95, 127, 127), (18, 22, 46, 255))
    for sx, sy, c in [
        (14, 16, 7), (32, 10, 13), (54, 18, 12), (96, 14, 7), (114, 24, 13),
        (22, 40, 13), (108, 44, 12), (16, 66, 13), (112, 68, 7), (84, 26, 13),
    ]:
        d.rectangle((sx, sy, sx + 1, sy + 1), P8[c] + (255,))

    # Soft luminous cobalt/indigo aura behind the centered PICO-8 jewel emblem
    cx, cy, s = 64, 52, 10
    aura = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
    ImageDraw.Draw(aura).ellipse((cx - 28, cy - 28, cx + 28, cy + 28), fill=(41, 140, 235, 72))
    im = Image.alpha_composite(im, aura.filter(ImageFilter.GaussianBlur(7)))
    d = ImageDraw.Draw(im)

    # Crisp dark-indigo 1-tile recessed frame ONLY right around the 3x3 jewel (no awkward black +!)
    d.rectangle((cx - 17, cy - 17, cx + 16, cy + 16), fill=(12, 18, 40, 220))
    for dx, dy, ci in [(0, -1, 8), (1, 0, 9), (0, 1, 11), (-1, 0, 12), (0, 0, 7),
                       (-1, -1, 14), (1, -1, 10), (1, 1, 12), (-1, 1, 13)]:
        x0, y0 = cx + dx * s - s // 2, cy + dy * s - s // 2
        d.rectangle((x0, y0, x0 + s - 1, y0 + s - 1), P8[ci] + (255,))

    for i, ci in enumerate((8, 9, 10, 11, 12)):
        by = 92 + i * 4
        d.rectangle((20 + i * 6, by, 107 - i * 6, by + 2), P8[ci] + (255,))
    return im.convert("RGB")


def screen_image(path):
    """Decode a raw screen capture written by platform/host/screen.cpp."""
    if not path:
        return None
    try:
        raw = Path(path).read_bytes()
    except OSError:
        return None
    if len(raw) < 8192 + 16:
        return None
    _require_pillow()
    screen, palette = raw[:8192], raw[8192:8208]
    colors = [PALETTE[(palette[i] & 15) + (16 if palette[i] & 128 else 0)]
              for i in range(16)]
    image = Image.new("RGB", (128, 128))
    image.putdata([colors[(screen[y * 64 + x // 2] >> (4 if x & 1 else 0)) & 15]
                   for y in range(128) for x in range(128)])
    return image


def cart_label_art(cart):
    """Return the cart's __label__ art, Starfall emblem, or None."""
    _require_pillow()
    label = getattr(cart, "label", None)
    if label is not None and any(label.array):
        image = Image.new("RGB", (128, 128))
        image.putdata([PALETTE[label[x, y]] for y in range(128) for x in range(128)])
        return image

    def has_sprite(index):
        return any(cart.rom.get4(mem_sprite_addr(index * 8 + x, y))
                   for y in range(8) for x in range(8))

    if (cart_title(cart).lower() == "starfall"
            and has_sprite(1) and has_sprite(2)):
        return starfall_emblem(cart)
    return None


def crt_screen(cart, capture=None, label_art=None):
    """Pick the CRT image: capture, then cart label/emblem, then standby."""
    if capture is not None:
        if not hasattr(capture, "convert"):
            capture = screen_image(capture)
        if capture is not None:
            return capture
    art = label_art if label_art is not None else cart_label_art(cart)
    if art is not None:
        return art
    return standby_screen()


def artwork(cart, screen):
    _require_pillow()
    if screen is not None and not hasattr(screen, "convert"):
        screen = screen_image(screen)
    label = cart_label_art(cart)
    game = crt_screen(cart, screen, label)
    icon = render_final_icon(label if label is not None else game)
    return icon, game, label


def render(cart, presentation, screen=None):
    """Render (icon, central mesh review) for callers that need flat images."""
    icon, game, label = artwork(cart, screen)
    model = scene.encode(game, label if label is not None else standby_screen())
    return icon, scene.preview(model)


def generate(cart_path, output, screen=None, vc_candidate=False, **options):
    """Write the HOME model, desktop review views, icon and metadata."""
    cart = read_cart(str(cart_path), CartFormat.p8)
    presentation = Presentation.from_cart(cart, **options)
    icon, game, label = artwork(cart, screen)
    Path(output).parent.mkdir(parents=True, exist_ok=True)
    icon.save(f"{output}-icon.png")
    model = scene.encode(game, label if label is not None else standby_screen(), vc_candidate)
    localized = None
    if vc_candidate:
        localized = scene.localized_title(presentation.display_title)
        Path(f"{output}-banner-ue.cgfx").write_bytes(localized)
    Path(f"{output}-banner.cgfx").write_bytes(model)
    for suffix, eye in (("", 0), ("-left", -1), ("-right", 1)):
        scene.preview(model, eye, localized=localized).save(f"{output}-banner{suffix}.png")
    Path(f"{output}-title.json").write_text(json.dumps(asdict(presentation), indent=2) + "\n",
                                           encoding="utf-8")
    return presentation


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cart_path", type=Path)
    parser.add_argument("output", type=Path, help="output path prefix")
    parser.add_argument("--vc-candidate", action="store_true")
    parser.add_argument("--profile", choices=PROFILES, default="game")
    parser.add_argument("--screen", type=Path, help="raw screen capture from screen-capture")
    parser.add_argument("--title", default="", help="override SMDH titles")
    parser.add_argument("--display-title", default="", help="override JSON display title")
    parser.add_argument("--publisher", default="P8VC")
    generate(**vars(parser.parse_args()))
