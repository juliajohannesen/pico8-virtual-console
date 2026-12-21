"""Generate a CIA's HOME Menu icon, banner and SMDH text from a text cart."""
import argparse
from dataclasses import asdict, dataclass
import json
import math
from pathlib import Path
import sys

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


def make_vgrad(size, c_top, c_bot):
    w, h = size
    im = Image.new("RGBA", (1, h))
    im.putdata([lerp_c(c_top, c_bot, y / max(1, h - 1)) for y in range(h)])
    return im.resize((w, h), Image.Resampling.BILINEAR)


def make_multi_hgrad(size, stops):
    w, h = size
    im = Image.new("RGBA", (w, 1))
    px = []
    for x in range(w):
        t = x / max(1, w - 1)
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


def add_soft_shadow(canvas, mask, offset=(0, 8), radius=12, color=(2, 6, 16), opacity=0.48):
    sh = Image.new("L", canvas.size, 0)
    sh.paste(mask, offset)
    sh = sh.filter(ImageFilter.GaussianBlur(radius))
    sh = sh.point(lambda v: int(v * opacity))
    solid = Image.new("RGBA", canvas.size, color + (255,))
    solid.putalpha(sh)
    canvas.alpha_composite(solid)


def draw_pico_gem(draw, cx, cy, s):
    for dx, dy, col in [
        (0, -1, P8[8]), (1, 0, P8[9]), (0, 1, P8[11]), (-1, 0, P8[12]), (0, 0, P8[7]),
    ]:
        x0 = cx + dx * s - s // 2
        y0 = cy + dy * s - s // 2
        draw.rectangle((x0, y0, x0 + s - 1, y0 + s - 1), fill=col + (255,))


def rounded_polygon_mask(size, pts, radius=8):
    m = Image.new("L", size, 0)
    ImageDraw.Draw(m).polygon(pts, fill=255)
    if radius > 0:
        b = m.filter(ImageFilter.GaussianBlur(radius * 0.65))
        m = b.point(lambda v: max(0, min(255, int((v - 104) * 5.2))))
    return m


def solve_8x8(A, b):
    """Pure-Python Gaussian elimination with partial pivoting for 8x8 perspective matrix."""
    M = [row[:] + [rhs] for row, rhs in zip(A, b)]
    n = 8
    for col in range(n):
        piv = max(range(col, n), key=lambda r: abs(M[r][col]))
        M[col], M[piv] = M[piv], M[col]
        div = M[col][col]
        for j in range(col, n + 1):
            M[col][j] /= div
        for r in range(n):
            if r != col:
                f = M[r][col]
                for j in range(col, n + 1):
                    M[r][j] -= f * M[col][j]
    return [M[i][n] for i in range(n)]


def perspective_coeffs(dst_quad, src_quad):
    """Return Pillow Image.Transform.PERSPECTIVE coeffs mapping dst pixels -> src coords."""
    A, b = [], []
    for (x, y), (u, v) in zip(dst_quad, src_quad):
        A.append([x, y, 1, 0, 0, 0, -u * x, -u * y])
        b.append(u)
        A.append([0, 0, 0, x, y, 1, -v * x, -v * y])
        b.append(v)
    return tuple(solve_8x8(A, b))


# =============================================================================
# 1. BACKGROUND: OFFICIAL SNES-VC-STYLE COBALT BLUEPRINT WALLPAPER
# =============================================================================
def build_vc_background(w=1024, h=512):
    base = make_multi_vgrad((w, h), [
        (0.0, (8, 19, 42, 255)),
        (0.45, (11, 26, 58, 255)),
        (1.0, (7, 16, 36, 255)),
    ])
    motif = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(motif)
    col = (20, 56, 122, 255)
    cut = (10, 23, 50, 255)

    # Left-edge cropped PICO-8 Cartridge
    cx, cy, cw, ch, cn = -64, 8, 236, 304, 54
    d.polygon([(cx, cy), (cx + cw - cn, cy), (cx + cw, cy + cn), (cx + cw, cy + ch), (cx, cy + ch)], fill=col)
    d.rounded_rectangle((cx + 36, cy + 58, cx + cw - 34, cy + 206), radius=14, fill=cut)
    for i in range(6):
        px = cx + 44 + i * 26
        d.rectangle((px, cy + ch - 66, px + 16, cy + ch - 20), fill=cut)

    # Top-center-left cropped Retro Gamepad
    gx, gy, gw, gh = 178, -80, 356, 166
    d.rounded_rectangle((gx, gy, gx + gw, gy + gh), radius=83, fill=col)
    d.ellipse((gx + 30, gy + 28, gx + 138, gy + 136), fill=cut)
    d.rectangle((gx + 72, gy + 48, gx + 96, gy + 116), fill=col)
    d.rectangle((gx + 50, gy + 70, gx + 118, gy + 94), fill=col)
    d.ellipse((gx + gw - 138, gy + 28, gx + gw - 30, gy + 136), fill=cut)
    d.ellipse((gx + gw - 118, gy + 76, gx + gw - 84, gy + 110), fill=col)
    d.ellipse((gx + gw - 76, gy + 50, gx + gw - 42, gy + 84), fill=col)

    # Top-right cropped CRT Monitor
    tx, ty, tw, th = 804, -26, 280, 240
    d.rounded_rectangle((tx, ty, tx + tw, ty + th), radius=34, fill=col)
    d.rounded_rectangle((tx + 34, ty + 32, tx + tw - 50, ty + th - 44), radius=16, fill=cut)
    d.ellipse((tx + tw - 34, ty + th - 34, tx + tw - 16, ty + th - 16), fill=cut)

    # Bottom-left flanking cropped Pocket Handheld
    bx, by, bw, bh = -26, 344, 240, 184
    d.rounded_rectangle((bx, by, bx + bw, by + bh), radius=38, fill=col)
    d.rounded_rectangle((bx + 62, by + 26, bx + bw - 62, by + bh - 26), radius=14, fill=cut)
    d.ellipse((bx + bw - 48, by + 56, bx + bw - 22, by + 82), fill=cut)
    d.ellipse((bx + bw - 48, by + 98, bx + bw - 22, by + 124), fill=cut)

    # Bottom-right flanking cropped PICO-8 Cartridge + Pixel Diamond
    rx, ry, rw, rh, rn = 824, 276, 244, 260, 52
    d.polygon([(rx, ry), (rx + rw - rn, ry), (rx + rw, ry + rn), (rx + rw, ry + rh), (rx, ry + rh)], fill=col)
    d.rounded_rectangle((rx + 36, ry + 54, rx + rw - 36, ry + 188), radius=14, fill=cut)
    dcx, dcy, ds = rx + rw // 2 - 4, ry + 120, 14
    for dx, dy in [(0, -2), (-1, -1), (1, -1), (-2, 0), (2, 0), (-1, 1), (1, 1), (0, 2)]:
        d.rectangle((dcx + dx * ds - 6, dcy + dy * ds - 6, dcx + dx * ds + 6, dcy + dy * ds + 6), fill=col)

    base = Image.alpha_composite(base, motif)
    # Soft cool-blue atmospheric stage glow behind the hero hardware so even dark screens pop!
    spot = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    ImageDraw.Draw(spot).ellipse((w * 0.14, -h * 0.04, w * 0.88, h * 0.72), fill=(64, 148, 248, 62))
    return Image.alpha_composite(base, spot.filter(ImageFilter.GaussianBlur(70)))


# =============================================================================
# 2. TRUE 3/4 PERSPECTIVE-WARPED SCULPTED VIRTUAL CONSOLE CRT (4x)
# =============================================================================
def draw_vc_crt_3d_4x(canvas_4x, x1=110, y1=10, w1=98, h1=67):
    """
    Renders a genuinely 3/4-perspective sculpted Nintendo VC CRT monitor at 4x:
    - Front bezel is subtly perspective-warped (left full height, right gently tapered ~4.5%
      with subtle top/bottom convergence toward right vanishing point!)
    - Fused smoothly with a curved, tapered brushed-pewter metallic right side cheek
    - Crisp luminous top-left rim highlight + subtle cool right-edge rim so dark carts pop!
    - Compact recessed 5-color PICO-8 jewel badge beside emerald power LED on bottom chin
    Returns exact 1x screen quad (tl, tr, br, bl) for razor-sharp single-pass compositing!
    """
    S = 4
    x, y, w, h = x1 * S, y1 * S, w1 * S, h1 * S
    depth_x = int(w * 0.21)
    front_w = w - depth_x
    front_h = h
    taper = int(front_h * 0.036)  # ~10px top & bottom taper on right edge of front face!
    rear_taper = int(front_h * 0.085)  # Rear housing tapers further like a real 3D CRT tube!
    r_front = int(front_h * 0.145)
    r_rear = int(front_h * 0.20)

    # --- A. Build 4x front bezel face flat first, then perspective-warp into 3/4 space ---
    pad = 16
    fw, fh = front_w + pad * 2, front_h + pad * 2
    front_flat = Image.new("RGBA", (fw, fh), (0, 0, 0, 0))

    fmask = Image.new("L", (fw, fh), 0)
    ImageDraw.Draw(fmask).rounded_rectangle((pad, pad, pad + front_w, pad + front_h), radius=r_front, fill=255)
    fgrad = make_multi_vgrad((fw, fh), [
        (0.0, (70, 78, 94, 255)),
        (0.14, (46, 52, 65, 255)),
        (0.55, (24, 28, 38, 255)),
        (1.0, (13, 16, 24, 255)),
    ])
    composite_masked(front_flat, fgrad, fmask)

    # Luminous top-left cushion specular highlight on front bezel
    bevel = Image.new("RGBA", (fw, fh), (0, 0, 0, 0))
    ImageDraw.Draw(bevel).rounded_rectangle(
        (pad + 3, pad + 3, pad + front_w - 3, pad + front_h - 3),
        radius=max(4, r_front - 3), outline=(222, 234, 250, 218), width=5
    )
    bmask = Image.new("L", (fw, fh), 0)
    ImageDraw.Draw(bmask).polygon([(0, 0), (fw, 0), (0, fh)], fill=242)
    composite_masked(front_flat, bevel, ImageChops.multiply(bmask.filter(ImageFilter.GaussianBlur(22)), fmask))

    # Crisp subtle rim around front bezel
    ImageDraw.Draw(front_flat).rounded_rectangle(
        (pad, pad, pad + front_w, pad + front_h), radius=r_front, outline=(12, 15, 22, 195), width=3
    )

    # Recessed screen cavity inside front_flat
    # Keep screen large and bold (~74% of front bezel area -> ~64x55 in 1x!)
    pad_lx = int(front_w * 0.088)
    pad_rx = int(front_w * 0.088)
    pad_ty = int(front_h * 0.075)
    pad_by = int(front_h * 0.120)
    cx0, cy0 = pad + pad_lx, pad + pad_ty
    cx1, cy1 = pad + front_w - pad_rx, pad + front_h - pad_by
    cr = 12

    fd = ImageDraw.Draw(front_flat)
    fd.rounded_rectangle((cx0 - 3, cy0 - 2, cx1 + 5, cy1 + 5), radius=cr + 3, fill=(108, 120, 142, 220))
    fd.rounded_rectangle((cx0 - 5, cy0 - 5, cx1 + 2, cy1 + 2), radius=cr + 3, fill=(4, 6, 10, 248))
    fd.rounded_rectangle((cx0, cy0, cx1, cy1), radius=cr, fill=(6, 8, 13, 255))

    # Compact, refined chin details: inlaid 5-color micro-jewel badge + glowing emerald power LED
    chin_y = (cy1 + (pad + front_h)) // 2 + 1
    led_x = cx1 - 8
    halo = Image.new("RGBA", (fw, fh), (0, 0, 0, 0))
    ImageDraw.Draw(halo).ellipse((led_x - 10, chin_y - 10, led_x + 10, chin_y + 10), fill=(0, 232, 130, 115))
    front_flat = Image.alpha_composite(front_flat, halo.filter(ImageFilter.GaussianBlur(5)))
    fd = ImageDraw.Draw(front_flat)
    fd.ellipse((led_x - 4, chin_y - 4, led_x + 4, chin_y + 4), fill=(28, 238, 118, 255))
    fd.ellipse((led_x - 2, chin_y - 2, led_x + 1, chin_y + 1), fill=(230, 255, 242, 255))

    # Compact recessed PICO-8 jewel badge (5 crisp 5x4 enamel pips inside a subtle dark bezel recess!)
    bx_start = cx1 - 68
    fd.rounded_rectangle((bx_start - 4, chin_y - 4, bx_start + 40, chin_y + 5), radius=2,
                         fill=(10, 12, 18, 235), outline=(64, 72, 88, 180), width=1)
    for i, col in enumerate((P8[8], P8[9], P8[10], P8[11], P8[12])):
        bx = bx_start + i * 7
        fd.rectangle((bx, chin_y - 2, bx + 5, chin_y + 3), fill=col + (238,))

    # Perspective warp front_flat so its right edge gently recedes inward!
    src_quad = [(pad, pad), (pad + front_w, pad), (pad + front_w, pad + front_h), (pad, pad + front_h)]
    dst_quad = [
        (pad, pad),
        (pad + front_w, pad + taper),
        (pad + front_w, pad + front_h - taper),
        (pad, pad + front_h),
    ]
    coeffs = perspective_coeffs(dst_quad, src_quad)
    front_warped = front_flat.transform((fw, fh), Image.Transform.PERSPECTIVE, coeffs, Image.Resampling.BICUBIC)

    # --- B. Build curved, smoothly tapered metallic pewter 3D side cheek ---
    side_mask = Image.new("L", canvas_4x.size, 0)
    smd = ImageDraw.Draw(side_mask)
    # Tapered rear capsule connecting seamlessly behind the warped front bezel
    rear_x0 = x + front_w - r_front * 2
    rear_x1 = x + w
    rear_y0 = y + rear_taper
    rear_y1 = y + front_h - rear_taper
    smd.rounded_rectangle((rear_x0, rear_y0, rear_x1, rear_y1), radius=r_rear, fill=255)
    smd.polygon([
        (x + front_w - r_front, y + taper // 2),
        (rear_x1 - r_rear // 2, rear_y0),
        (rear_x1 - r_rear // 2, rear_y1),
        (x + front_w - r_front, y + front_h - taper // 2),
    ], fill=255)
    # Union with warped front alpha for seamless unified silhouette!
    warped_alpha = front_warped.getchannel("A")
    front_full_mask = Image.new("L", canvas_4x.size, 0)
    front_full_mask.paste(warped_alpha, (x - pad, y - pad))
    unified_mask = ImageChops.lighter(side_mask, front_full_mask)

    # Soft tight grounding & backdrop shadow
    add_soft_shadow(canvas_4x, unified_mask, offset=(6, 9), radius=12, color=(2, 6, 16), opacity=0.52)
    contact = Image.new("L", canvas_4x.size, 0)
    ImageDraw.Draw(contact).ellipse((x + 14, y + front_h - 10, x + w - 10, y + front_h + 9), fill=255)
    add_soft_shadow(canvas_4x, contact, offset=(0, 3), radius=7, color=(1, 4, 12), opacity=0.60)

    # Smooth curved brushed-pewter metallic gradient on right cheek (matches official SNES VC!)
    side_grad = make_multi_hgrad((w, front_h), [
        (0.00, (54, 62, 76, 255)),
        (0.68, (88, 98, 114, 255)),
        (0.77, (164, 176, 194, 255)),
        (0.84, (214, 224, 238, 255)),
        (0.92, (148, 158, 174, 255)),
        (1.00, (74, 84, 100, 255)),
    ])
    v_mod = make_multi_vgrad((w, front_h), [
        (0.0, (255, 255, 255, 255)),
        (0.18, (252, 254, 255, 255)),
        (0.74, (204, 212, 224, 255)),
        (1.0, (124, 132, 148, 255)),
    ])
    side_full = Image.new("RGBA", canvas_4x.size, (0, 0, 0, 0))
    side_full.paste(ImageChops.multiply(side_grad, v_mod), (x, y))
    composite_masked(canvas_4x, side_full, unified_mask)

    # Subtle cool rim catchlight on right rear edge so CRT never merges into dark navy bg
    rim = Image.new("RGBA", canvas_4x.size, (0, 0, 0, 0))
    ImageDraw.Draw(rim).rounded_rectangle(
        (rear_x0, rear_y0 + 1, rear_x1 - 2, rear_y1 - 1), radius=r_rear, outline=(196, 214, 238, 130), width=3
    )
    composite_masked(canvas_4x, rim, side_mask)

    # Composite the perspective-warped cushion front bezel seamlessly over the side housing!
    canvas_4x.alpha_composite(front_warped, (x - pad, y - pad))

    # Compute exact 1x destination quad for the crisp screen inside the warped CRT cavity!
    # Forward-map the 4 inner screen corners from flat space -> warped space -> 1x coords
    inv_c = perspective_coeffs(src_quad, dst_quad)
    def fwd(u, v):
        a, b, c, d, e, f, g, h_ = inv_c
        denom = g * u + h_ * v + 1.0
        wx = (a * u + b * v + c) / denom
        wy = (d * u + e * v + f) / denom
        return ((x - pad + wx) / S, (y - pad + wy) / S)

    sp = 6
    s_tl = fwd(cx0 + sp, cy0 + sp)
    s_tr = fwd(cx1 - sp, cy0 + sp)
    s_br = fwd(cx1 - sp, cy1 - sp)
    s_bl = fwd(cx0 + sp, cy1 - sp)
    return (s_tl, s_tr, s_br, s_bl)


# =============================================================================
# 3. SCULPTED 3/4 PICO-8 FANTASY CONSOLE DECK + CART + FORESHORTENED GAMEPAD (4x)
# =============================================================================
def draw_foreshortened_gamepad_4x(canvas_4x, cx, cy, gw, gh, angle_deg=-8, y_squash=0.88):
    """Sculpted rounded 3D retro PICO-8 gamepad with realistic foreshortening & contact shadow."""
    pad = 36
    lw, lh = gw + pad * 2, gh + pad * 2
    layer = Image.new("RGBA", (lw, lh), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    gx, gy, gr = pad, pad, gh // 2

    # 3D bottom molded thickness
    d.rounded_rectangle((gx, gy + 6, gx + gw, gy + gh + 6), radius=gr, fill=(104, 100, 104, 255))
    gmask = Image.new("L", (lw, lh), 0)
    ImageDraw.Draw(gmask).rounded_rectangle((gx, gy, gx + gw, gy + gh), radius=gr, fill=255)
    ggrad = make_multi_vgrad((lw, lh), [
        (0.0, (250, 247, 242, 255)),
        (0.5, (232, 228, 222, 255)),
        (1.0, (190, 186, 180, 255)),
    ])
    composite_masked(layer, ggrad, gmask)
    d.rounded_rectangle((gx + 2, gy + 2, gx + gw - 2, gy + gh - 2), radius=gr - 2,
                        outline=(255, 254, 250, 220), width=2)
    d.rounded_rectangle((gx, gy, gx + gw, gy + gh), radius=gr, outline=(84, 80, 86, 195), width=2)

    # Recessed control dishes with subtle inner rim
    d.ellipse((gx + 7, gy + 5, gx + gh - 2, gy + gh - 5), fill=(180, 176, 172, 255), outline=(244, 240, 236, 180), width=1)
    d.ellipse((gx + gw - gh + 2, gy + 5, gx + gw - 7, gy + gh - 5), fill=(180, 176, 172, 255), outline=(244, 240, 236, 180), width=1)

    # Crisp D-pad with shadow
    dcx, dcy = gx + gh // 2 + 2, gy + gh // 2
    d.rectangle((dcx - 9, dcy - 2, dcx + 10, dcy + 5), fill=(120, 116, 114, 160))
    d.rectangle((dcx - 3, dcy - 8, dcx + 5, dcy + 10), fill=(120, 116, 114, 160))
    d.rectangle((dcx - 9, dcy - 3, dcx + 9, dcy + 3), fill=(36, 38, 48, 255))
    d.rectangle((dcx - 3, dcy - 9, dcx + 3, dcy + 9), fill=(36, 38, 48, 255))
    d.ellipse((dcx - 2, dcy - 2, dcx + 2, dcy + 2), fill=(72, 76, 90, 255))

    # Start / Select pills
    mcx, mcy = gx + gw // 2, gy + gh // 2 + 2
    d.line((mcx - 7, mcy + 2, mcx - 2, mcy - 3), fill=(110, 106, 112, 225), width=3)
    d.line((mcx + 2, mcy + 2, mcx + 7, mcy - 3), fill=(110, 106, 112, 225), width=3)

    # PICO-8 O / X tactile buttons (coral red + sky blue)
    bcx, bcy = gx + gw - gh // 2 - 2, gy + gh // 2
    d.ellipse((bcx - 11, bcy - 1, bcx - 1, bcy + 9), fill=P8[8] + (255,), outline=(142, 16, 48, 225), width=2)
    d.ellipse((bcx + 1, bcy - 9, bcx + 11, bcy + 1), fill=P8[12] + (255,), outline=(18, 92, 158, 225), width=2)
    d.ellipse((bcx - 8, bcy + 1, bcx - 5, bcy + 3), fill=(255, 206, 220, 225))
    d.ellipse((bcx + 4, bcy - 7, bcx + 7, bcy - 5), fill=(210, 245, 255, 225))

    # Gentle 3D foreshortening (Y squash) then slight organic tabletop tilt!
    sq_h = max(1, int(round(lh * y_squash)))
    squashed = layer.resize((lw, sq_h), Image.Resampling.BICUBIC)
    rot = squashed.rotate(angle_deg, resample=Image.Resampling.BICUBIC, expand=True)

    # Tight grounded tabletop contact shadow underneath gamepad
    sh = Image.new("L", canvas_4x.size, 0)
    px, py = cx - rot.width // 2, cy - rot.height // 2
    sh.paste(rot.getchannel("A"), (px, py))
    add_soft_shadow(canvas_4x, sh, offset=(2, 5), radius=6, color=(2, 6, 16), opacity=0.62)
    canvas_4x.alpha_composite(rot, (px, py))


def draw_pico_console_deck_4x(canvas_4x, x1=49, y1=26, w1=72, h1=51, cart_art=None):
    """
    Unified 3/4 sculpted PICO-8 Fantasy Console Deck + recessed cartridge collar + side vents +
    glowing power LED + slotted PICO-8 cartridge + foreshortened gamepad.
    Bottom stays strictly <= y=78 in 1x -> generous ~10px clearance above 400x240 title card!
    """
    S = 4
    x, y, w, h = x1 * S, y1 * S, w1 * S, h1 * S
    top_y = y + int(h * 0.44)
    deck_th = int(h * 0.21)
    skew = int(w * 0.115)

    p_tl = (x + skew, top_y)
    p_tr = (x + w - 6, top_y - int(h * 0.045))
    p_br = (x + w - int(skew * 0.72), top_y + int(h * 0.27))
    p_bl = (x + 6, top_y + int(h * 0.30))
    f_bl = (p_bl[0], p_bl[1] + deck_th)
    f_br = (p_br[0], p_br[1] + deck_th)
    r_br = (p_tr[0], p_tr[1] + deck_th - 4)

    body_mask = rounded_polygon_mask(canvas_4x.size, [p_tl, p_tr, r_br, f_br, f_bl, p_bl], radius=8)
    add_soft_shadow(canvas_4x, body_mask, offset=(4, 8), radius=10, color=(2, 6, 16), opacity=0.56)

    # Right side cheek with subtle molded cooling vent grooves!
    rm_raw = Image.new("L", canvas_4x.size, 0)
    ImageDraw.Draw(rm_raw).polygon([p_br, p_tr, r_br, f_br], fill=255)
    rmask = ImageChops.multiply(rm_raw, body_mask)
    composite_masked(canvas_4x, make_vgrad(canvas_4x.size, (166, 162, 160, 255), (106, 102, 104, 255)), rmask)

    draw = ImageDraw.Draw(canvas_4x)
    # Subtle cooling vent slots on right deck wall
    for i in range(4):
        t = 0.25 + i * 0.16
        vx = int(p_br[0] + (p_tr[0] - p_br[0]) * t)
        vy0 = int(p_br[1] + (p_tr[1] - p_br[1]) * t) + 10
        vy1 = vy0 + int(deck_th * 0.48)
        draw.line((vx, vy0, vx, vy1), fill=(72, 68, 72, 190), width=2)

    # Front face
    fm_raw = Image.new("L", canvas_4x.size, 0)
    ImageDraw.Draw(fm_raw).polygon([p_bl, p_br, f_br, f_bl], fill=255)
    composite_masked(canvas_4x, make_vgrad(canvas_4x.size, (220, 216, 210, 255), (168, 164, 160, 255)),
                     ImageChops.multiply(fm_raw, body_mask))

    # Top shell
    tm_raw = rounded_polygon_mask(canvas_4x.size, [p_tl, p_tr, p_br, p_bl], radius=7)
    tgrad = make_multi_vgrad(canvas_4x.size, [
        (0.0, (254, 251, 246, 255)),
        (0.50, (244, 240, 234, 255)),
        (1.0, (224, 219, 212, 255)),
    ])
    composite_masked(canvas_4x, tgrad, ImageChops.multiply(tm_raw, body_mask))

    # Crisp specular top-front molded bevel
    draw.line([(p_bl[0] + 4, p_bl[1]), (p_br[0] - 4, p_br[1])], fill=(255, 254, 250, 238), width=4)
    draw.line([(p_tl[0] + 3, p_tl[1] + 2), (p_bl[0] + 3, p_bl[1] - 3)], fill=(255, 254, 250, 205), width=3)
    draw.line([(p_br[0], p_br[1]), (p_tr[0] - 2, p_tr[1] + 2)], fill=(182, 178, 174, 210), width=2)

    # Recessed molded top deck collar plate (gives authentic 3D hardware depth!)
    draw.polygon([(p_tl[0] + 18, p_tl[1] + 5), (p_tr[0] - 24, p_tr[1] + 5),
                  (p_br[0] - 24, p_br[1] - 6), (p_bl[0] + 20, p_bl[1] - 6)],
                 fill=(222, 218, 212, 215), outline=(190, 186, 180, 225))

    # Recessed dark slate controller-port front bay with beveled lip
    pb_x0 = p_bl[0] + int((p_br[0] - p_bl[0]) * 0.09)
    pb_x1 = p_bl[0] + int((p_br[0] - p_bl[0]) * 0.90)
    pb_y0 = int(p_bl[1] + deck_th * 0.22)
    pb_y1 = int(p_bl[1] + deck_th * 0.78)
    dy_s = p_br[1] - p_bl[1]
    s0, s1 = int(dy_s * 0.09), int(dy_s * 0.90)
    # Top recess overhang shadow + bottom catchlight lip
    draw.line([(pb_x0, pb_y1 + s0 + 2), (pb_x1, pb_y1 + s1 + 2)], fill=(236, 232, 228, 195), width=2)
    draw.polygon([(pb_x0, pb_y0 + s0), (pb_x1, pb_y0 + s1),
                  (pb_x1, pb_y1 + s1), (pb_x0, pb_y1 + s0)], fill=(32, 36, 50, 255))
    # Subtle PICO-8 5-color badge on left of front panel
    for i, col in enumerate((P8[8], P8[9], P8[10], P8[11], P8[12])):
        px = pb_x0 + 10 + i * 8
        py = pb_y0 + s0 + 6
        draw.rectangle((px, py, px + 5, py + 6), fill=col + (245,))
    # Recessed controller port sockets
    for k in range(2):
        cx_p = pb_x1 - 22 - k * 22
        cy_p = (pb_y0 + pb_y1) // 2 + s1 - 1
        draw.ellipse((cx_p - 6, cy_p - 6, cx_p + 6, cy_p + 6),
                     fill=(14, 16, 24, 255), outline=(92, 96, 114, 215), width=2)

    # Power & Reset tactile buttons + tiny glowing amber-red power LED on front-left top deck!
    bx, by = p_bl[0] + 18, p_bl[1] - 16
    draw.rounded_rectangle((bx, by, bx + 20, by + 10), radius=4, fill=P8[8] + (255,), outline=(145, 18, 48, 210), width=2)
    draw.rounded_rectangle((bx + 25, by - 2, bx + 44, by + 8), radius=4, fill=(138, 134, 150, 255), outline=(82, 78, 94, 210), width=2)
    # Tiny glowing power indicator dot right beside power button
    lx_led, ly_led = bx - 8, by + 5
    draw.ellipse((lx_led - 3, ly_led - 3, lx_led + 3, ly_led + 3), fill=(255, 68, 98, 255))
    draw.point((lx_led - 1, ly_led - 1), fill=(255, 232, 238, 255))

    # Deep recessed cartridge well collar with bevel lip!
    slot_x0 = int(p_tl[0] + (p_tr[0] - p_tl[0]) * 0.11)
    slot_x1 = int(p_tl[0] + (p_tr[0] - p_tl[0]) * 0.81)
    slot_y0 = int(top_y + h * 0.055)
    slot_y1 = int(top_y + h * 0.135)
    # Raised outer collar bevel
    draw.polygon([(slot_x0 - 8, slot_y0 - 3), (slot_x1 + 8, slot_y0 - 8),
                  (slot_x1 - 2, slot_y1 - 2), (slot_x0 - 14, slot_y1 + 3)],
                 fill=(196, 192, 188, 255), outline=(248, 245, 240, 210))
    # Dark inner slot well
    draw.polygon([(slot_x0 - 4, slot_y0), (slot_x1 + 4, slot_y0 - 5),
                  (slot_x1 - 4, slot_y1 - 5), (slot_x0 - 10, slot_y1)], fill=(28, 32, 44, 255))

    # --- B. Authentic Slotted PICO-8 Cartridge ---
    cw = int((slot_x1 - slot_x0) * 0.88)
    ch = int(h * 0.56)
    cx0 = slot_x0 + 5
    cy1 = slot_y0 + 7
    cy0 = cy1 - ch
    cham = int(cw * 0.21)
    cdx, cdy = 14, -6

    # Soft contact AO shadow cast by cartridge onto deck
    ao = Image.new("L", canvas_4x.size, 0)
    ImageDraw.Draw(ao).polygon([(cx0 + cw, cy1 - 2), (cx0 + cw + 24, cy1 - 12),
                                (cx0 + cw + 14, cy1 + 6), (cx0 + 4, cy1 + 6)], fill=255)
    add_soft_shadow(canvas_4x, ao, offset=(0, 0), radius=4, color=(20, 22, 34), opacity=0.40)

    # 3D Cartridge side + top bevel
    draw.polygon([(cx0 + cw - cham, cy0), (cx0 + cw - cham + cdx, cy0 + cdy),
                  (cx0 + cw + cdx, cy0 + cham + cdy), (cx0 + cw + cdx, cy1 - 6),
                  (cx0 + cw, cy1), (cx0 + cw, cy0 + cham)], fill=(136, 134, 146, 255))
    draw.polygon([(cx0, cy0), (cx0 + cdx, cy0 + cdy),
                  (cx0 + cw - cham + cdx, cy0 + cdy), (cx0 + cw - cham, cy0)], fill=(214, 212, 220, 255))

    # Front face of PICO-8 cartridge
    cfront = [(cx0, cy0), (cx0 + cw - cham, cy0), (cx0 + cw, cy0 + cham), (cx0 + cw, cy1), (cx0, cy1)]
    cf_m = Image.new("L", canvas_4x.size, 0)
    ImageDraw.Draw(cf_m).polygon(cfront, fill=255)
    composite_masked(canvas_4x, make_vgrad(canvas_4x.size, (116, 114, 128, 255), (72, 70, 84, 255)), cf_m)
    draw.polygon(cfront, outline=(36, 36, 48, 220), width=2)
    draw.line([(cx0 + 2, cy0 + 2), (cx0 + cw - cham - 2, cy0 + 2)], fill=(202, 200, 214, 228), width=2)
    draw.line([(cx0 + 2, cy0 + 2), (cx0 + 2, cy1 - 2)], fill=(174, 172, 186, 185), width=2)

    draw_pico_gem(draw, cx0 + 18, cy0 + 13, 3)
    for g in range(3):
        gy = cy0 + 8 + g * 5
        draw.line((cx0 + 34, gy, cx0 + cw - cham - 6, gy), fill=(48, 48, 60, 190), width=2)

    # Recessed cart sticker art
    lx0, ly0, lx1, ly1 = cx0 + 10, cy0 + 25, cx0 + cw - 10, cy1 - 6
    draw.rounded_rectangle((lx0 - 2, ly0 - 2, lx1 + 2, ly1 + 2), radius=4, fill=(20, 22, 34, 255))
    if cart_art is not None:
        canvas_4x.paste(cart_art.convert("RGB").resize((lx1 - lx0, ly1 - ly0), Image.Resampling.BOX), (lx0, ly0))
    else:
        # Rich, classic Lexaloffle vintage cartridge sticker (deep twilight indigo + mountain silhouette +
        # jewel emblem + sleek horizon spectrum pinstripe — rich without distracting from CRT!)
        lm = Image.new("L", canvas_4x.size, 0)
        ImageDraw.Draw(lm).rounded_rectangle((lx0, ly0, lx1, ly1), radius=3, fill=255)
        composite_masked(canvas_4x, make_vgrad(canvas_4x.size, (36, 56, 110, 255), (16, 24, 52, 255)), lm)
        # Subtle atmospheric geometric mountain ridge silhouette in muted cobalt
        mid_y = ly0 + int((ly1 - ly0) * 0.62)
        draw.polygon([(lx0, ly1), (lx0 + 26, mid_y - 12), (lx0 + 52, mid_y + 4),
                      (lx0 + 82, mid_y - 18), (lx1, mid_y + 2), (lx1, ly1)], fill=(22, 34, 72, 255))
        # Tiny pixel stars
        for sx, sy in [(lx0 + 14, ly0 + 10), (lx1 - 16, ly0 + 14), (lx0 + 24, ly0 + 22)]:
            draw.rectangle((sx, sy, sx + 2, sy + 2), fill=(194, 210, 240, 200))
        # Centered iconic PICO-8 jewel emblem
        draw_pico_gem(draw, (lx0 + lx1) // 2, ly0 + int((ly1 - ly0) * 0.34), 5)
        # Sleek 5-color spectrum pinstripe at bottom
        sy_b = ly1 - 14
        bar_w = (lx1 - lx0 - 12) // 5
        for i, col in enumerate((P8[8], P8[9], P8[10], P8[11], P8[12])):
            bx0 = lx0 + 6 + i * bar_w
            draw.rectangle((bx0, sy_b, bx0 + bar_w - 2, sy_b + 5), fill=col + (232,))
        draw.line((lx0 + 6, sy_b + 9, lx1 - 6, sy_b + 9), fill=(210, 214, 228, 160), width=2)

    # --- C. Foreshortened, scaled-down (-10%), gently angled (-8 deg) compact gamepad ---
    gw, gh = int(w * 0.54), int(h * 0.23)
    draw_foreshortened_gamepad_4x(canvas_4x, cx=x + int(w * 0.72), cy=y + h - gh // 2 - 4,
                                  gw=gw, gh=gh, angle_deg=-8, y_squash=0.88)


# =============================================================================
# 4. LUMINANCE-PRESERVING PIXEL-ART DOWNSAMPLER (MAKES CELESTE POP AT 1x!)
# =============================================================================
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


def composite_perspective_crt_screen(banner_1x, screen_img, screen_quad_1x):
    """
    Composite the crisp 128x128 PICO-8 screen cleanly into the perspective-warped CRT quad
    with subtle inner tube bevel shadow, gentle scanlines, and feathered corner glass sheen.
    """
    # Render at 2x of final screen size (128x112) so the subtle ~3% perspective taper is
    # anti-aliased cleanly without blurring pixel art!
    tl, tr, br, bl = screen_quad_1x
    min_x = int(math.floor(min(p[0] for p in screen_quad_1x)))
    min_y = int(math.floor(min(p[1] for p in screen_quad_1x)))
    max_x = int(math.ceil(max(p[0] for p in screen_quad_1x)))
    max_y = int(math.ceil(max(p[1] for p in screen_quad_1x)))
    bw, bh = max_x - min_x, max_y - min_y

    # First produce luminance-preserved crisp 1x-sized base screen (exact target resolution)
    scr = crisp_pixel_downsample(screen_img, (bw, bh)).convert("RGBA")

    # Apply subtle inner CRT recess shadow + faint scanlines + feathered glass glint
    ov = Image.new("RGBA", (bw, bh), (0, 0, 0, 0))
    od = ImageDraw.Draw(ov)
    od.line((0, 0, bw - 1, 0), fill=(0, 0, 0, 78))
    od.line((0, 0, 0, bh - 1), fill=(0, 0, 0, 58))
    od.line((0, bh - 1, bw - 1, bh - 1), fill=(255, 255, 255, 16))
    for yy in range(1, bh - 1, 2):
        od.line((1, yy, bw - 2, yy), fill=(0, 0, 0, 13))

    gl = Image.new("RGBA", (bw, bh), (0, 0, 0, 0))
    gd = ImageDraw.Draw(gl)
    gd.polygon([(0, 0), (int(bw * 0.38), 0), (0, int(bh * 0.26))], fill=(255, 255, 255, 18))
    gd.polygon([(0, 0), (int(bw * 0.16), 0), (0, int(bh * 0.11))], fill=(255, 255, 255, 15))
    ov = Image.alpha_composite(ov, gl.filter(ImageFilter.GaussianBlur(1.3)))
    scr = Image.alpha_composite(scr, ov)

    # Rounded corner alpha mask on source screen
    sm = Image.new("L", (bw, bh), 0)
    ImageDraw.Draw(sm).rounded_rectangle((0, 0, bw - 1, bh - 1), radius=2, fill=255)
    scr.putalpha(sm)

    # Subtle perspective warp into the exact CRT cavity quad (done at 2x then LANCZOS -> 1x!)
    S2 = 2
    scr2 = scr.resize((bw * S2, bh * S2), Image.Resampling.NEAREST)
    src_q = [(0, 0), (bw * S2, 0), (bw * S2, bh * S2), (0, bh * S2)]
    dst_q = [((p[0] - min_x) * S2, (p[1] - min_y) * S2) for p in screen_quad_1x]
    c = perspective_coeffs(dst_q, src_q)
    warped2 = scr2.transform((bw * S2, bh * S2), Image.Transform.PERSPECTIVE, c, Image.Resampling.BICUBIC)
    warped1 = warped2.resize((bw, bh), Image.Resampling.LANCZOS)

    b_rgba = banner_1x.convert("RGBA")
    b_rgba.alpha_composite(warped1, (min_x, min_y))
    return b_rgba.convert("RGB")


# =============================================================================
# 5. 48x48 SCULPTED PICO-8 CARTRIDGE ICON (10/10 — INLAID JEWELS + DEEP BEVEL!)
# =============================================================================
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


# =============================================================================
# 6. STARFALL EMBLEM & SOFTENED FALLBACK STANDBY ART
# =============================================================================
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


def render_master(screen_img, label_img=None):
    _require_pillow()
    canvas = build_vc_background(1024, 512)
    # CRT: 1x x=110..208 (w=98), y=10..77 (h=67) -> 400x240 y=19..144!
    scr_quad_1x = draw_vc_crt_3d_4x(canvas, x1=110, y1=10, w1=98, h1=67)
    # Console + foreshortened Gamepad: 1x x=49..121 (w=72), y=26..77 (h=51) -> 400x240 y=49..144!
    # Generous ~12px gap above white title card (y=158)!
    draw_pico_console_deck_4x(canvas, x1=49, y1=26, w1=72, h1=51, cart_art=label_img)

    banner_1x = canvas.resize((256, 128), Image.Resampling.LANCZOS).convert("RGB")
    banner_1x = composite_perspective_crt_screen(banner_1x, screen_img, scr_quad_1x)
    icon_1x = render_final_icon(label_img if label_img is not None else screen_img)
    return banner_1x, icon_1x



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


def render(cart, presentation, screen=None):
    """Render (icon, banner) images for a cart and presentation metadata."""
    _require_pillow()
    if screen is not None and not hasattr(screen, "convert"):
        screen = screen_image(screen)
    label = cart_label_art(cart)
    banner, icon = render_master(crt_screen(cart, screen, label), label)
    return icon, banner


def generate(cart_path, output, screen=None, **options):
    """Write PREFIX-icon.png, PREFIX-banner.png and PREFIX-title.json."""
    cart = read_cart(str(cart_path), CartFormat.p8)
    presentation = Presentation.from_cart(cart, **options)
    icon, banner = render(cart, presentation, screen)
    Path(output).parent.mkdir(parents=True, exist_ok=True)
    icon.save(f"{output}-icon.png")
    banner.save(f"{output}-banner.png")
    Path(f"{output}-title.json").write_text(json.dumps(asdict(presentation), indent=2) + "\n",
                                           encoding="utf-8")
    return presentation


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cart_path", type=Path)
    parser.add_argument("output", type=Path, help="output path prefix")
    parser.add_argument("--profile", choices=PROFILES, default="game")
    parser.add_argument("--screen", type=Path, help="raw screen capture from screen-capture")
    parser.add_argument("--title", default="", help="override SMDH titles")
    parser.add_argument("--display-title", default="", help="override JSON display title")
    parser.add_argument("--publisher", default="P8VC")
    generate(**vars(parser.parse_args()))
