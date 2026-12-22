"""Fill the HOME Menu mesh and render illustrative desktop review views."""
import math
from pathlib import Path
import struct

CAMERA_Z = 44.786
PREVIEW_HALF_BASELINE = 2

# Atlas regions in pixels (left, top, width, height), shared with the mesh generator.
ATLAS_SIZE = (256, 128)
SCREEN = (0, 0, 128, 128)
LABEL = (128, 0, 64, 64)
LOGO = (128, 64, 105, 27)

# Slime Climb PICO-8 PNG, x=15..49, y=6..14. The eight colored tips
# use the reference RGB values. Keep the mark independent of game artwork.
WORDMARK = (
    "................................r..",
    "...............................o#s.",
    "..............................y###p",
    "...............................g#v.",
    ".####.####..###..####.....####..b..",
    "##.##..##..##...##.##.....#..#.....",
    "#####..##..##...##.##.##.#####.....",
    "##.....##..##...##.##....##..#.....",
    "##....####.####.####.....#####.....",
)
INK = {
    ".": (85, 85, 102), "#": (255, 255, 255),
    "r": (255, 3, 79), "o": (252, 152, 2), "s": (252, 204, 189),
    "y": (254, 231, 38), "p": (254, 119, 170), "g": (1, 225, 48),
    "v": (132, 112, 169), "b": (41, 172, 253),
}
PLAQUE_SIZE = (256, 64)
FONT = Path(__file__).with_name("fonts") / "NunitoSans-Variable.ttf"


def _texels(width, height):
    """PICA200 stores 8x8 tiles in Morton order."""
    tile = [((i & 1) | (i >> 1 & 2) | (i >> 2 & 4),
             (i >> 1 & 1) | (i >> 2 & 2) | (i >> 3 & 4)) for i in range(64)]
    for y in range(0, height, 8):
        for x in range(0, width, 8):
            for u, v in tile:
                yield x + u, y + v


def tiled_rgba4(atlas):
    pixels = atlas.load()
    data = bytearray()
    for xy in _texels(*atlas.size):
        r, g, b, a = pixels[xy]
        data.append((b & 240) | (a >> 4))
        data.append((r & 240) | (g >> 4))
    return data


def _plaque_image(data):
    from PIL import Image
    image = Image.new("LA", PLAQUE_SIZE)
    pixels = image.load()
    for xy, (alpha, luminance) in zip(_texels(*image.size), struct.iter_unpack("BB", data), strict=True):
        pixels[xy] = luminance, alpha
    return image


def _plaque(display_title, author):
    """User-supplied Galaga CIA, USA English CBMD slot 10, localized COMMON2 LA8 payload."""
    from PIL import ImageDraw, ImageFont

    data = bytearray(Path(__file__).with_name("common2.la8").read_bytes())
    face = _plaque_image(data).getchannel("L")
    # Replace Galaga and Released: 1988 from a clean column of the same
    # row of the gradient. Keep every source alpha byte, even at the corners.
    for left, top, right, bottom in ((143, 17, 203, 33), (107, 35, 238, 47)):
        for y in range(top, bottom):
            face.paste(face.getpixel((98, y)), (left, y, right, y + 1))

    draw = ImageDraw.Draw(face)

    def font_at(size):
        font = ImageFont.truetype(FONT, size)
        font.set_variation_by_name("ExtraBold")
        return font

    def fits(font, text, height):
        left, top, right, bottom = font.getbbox(text)
        return right - left <= 146 and bottom - top <= height

    def lettering(font, text, center, height_of=None):
        left, _, right, _ = font.getbbox(text)
        _, top, _, bottom = font.getbbox(height_of or text)
        draw.text((172 - (right + left) // 2, center - (bottom + top) // 2),
                  text, font=font, fill=50)

    def ellipsized(font, text, height):
        while text and not fits(font, text.rstrip() + "…", height):
            text = text[:-1]
        return text.rstrip() + "…"

    text = display_title[:128]
    for size in range(20, 12, -1):
        font = font_at(size)
        if fits(font, text, 20):
            lettering(font, text, 23)
            break
    else:
        # Prefer two balanced lines to discarding any part of a long title.
        splits = [(text[:i], text[i+1:]) for i, c in enumerate(text) if c == " "]
        pairs = [(a, b) for a, b in splits if fits(font, a, 13) and fits(font, b, 13)]
        if pairs:
            a, b = min(pairs, key=lambda pair: abs(font.getlength(pair[0]) - font.getlength(pair[1])))
            lettering(font, a, 14)
            lettering(font, b, 29)
        else:
            lettering(font, ellipsized(font, text, 20), 23)

    # Smaller than the title, and clear of its second line.
    author = author or "PICO-8"
    for size in range(15, 8, -1):
        font = font_at(size)
        if fits(font, author, 14):
            break
    else:
        author = ellipsized(font, author, 14)
    # Center on capitals so descenders do not move the baseline.
    lettering(font, author, 43, "PICO-8")
    pixels = face.load()
    data[1::2] = bytes(pixels[xy] for xy in _texels(*face.size))
    return data


def localized_title(display_title, author=""):
    """USA English plaque: the title above its author, or PICO-8 if unknown."""
    header = Path(__file__).with_name("vc-ue.cgfx-header").read_bytes()
    return header + _plaque(display_title, author)


def encode(screen, label, vc_candidate=False):
    from PIL import Image
    template = "vc.cgfx-header" if vc_candidate else "banner.cgfx-header"
    header = Path(__file__).with_name(template).read_bytes()
    # The opaque material multiplies vertex colors by this texture.
    # All unlettered hardware samples a white texel outside the screen and label.
    atlas = Image.new("RGBA", ATLAS_SIZE, "white")
    for image, region in ((screen, SCREEN), (label, LABEL)):
        atlas.paste(image.convert("RGB").resize(region[2:], Image.Resampling.BOX), region[:2])
    # Separate UVs on the cartridge plastic leave the whole sticker intact.
    # Enlarge the mask by an integer factor to preserve its outer strokes
    # under the half-texel UV inset. The background matches the slate shell.
    mark = Image.new("RGB", (len(WORDMARK[0]), len(WORDMARK)))
    mark.putdata([INK[c] for row in WORDMARK for c in row])
    atlas.paste(mark.resize(LOGO[2:], Image.Resampling.NEAREST), LOGO[:2])
    model = header + tiled_rgba4(atlas) + (b"" if vc_candidate else bytes(8))
    if len(model) != struct.unpack_from("<I", header, 12)[0]:
        raise ValueError("CGFX texture does not match the banner template")
    return model


def _geometry(model, localized=None):
    """Read the actual CGFX buffers used by HOME, including its solid mesh."""
    def ptr(offset):
        return offset + struct.unpack_from("<i", model, offset)[0]

    def buffer(offset):
        start = ptr(offset + 4)
        return model[start:start + struct.unpack_from("<I", model, offset)[0]]

    cmdl = ptr(ptr(0x20) + 40)
    atlas = _texture(model, b"COMMON5" if localized else b"atlas")
    for index in range(struct.unpack_from("<I", model, cmdl + 180)[0]):
        mesh = ptr(ptr(cmdl + 184) + index * 4)
        shape_index, material_index = struct.unpack_from("<II", model, mesh + 24)
        shape = ptr(ptr(cmdl + 200) + 4 * shape_index)
        group = ptr(ptr(shape + 48))
        primitive = ptr(ptr(group + 16))
        indices = ptr(ptr(primitive + 4))
        streams = ptr(shape + 60)
        if material_index == 1:
            # Original VC title: four XYZ/UV vertices, constant normal.
            vertices = list(struct.iter_unpack("<5f", buffer(ptr(streams) + 20)))
            triangles = list(struct.iter_unpack("<3B", buffer(indices + 8)))
            yield ([v[:3] for v in vertices], [(1, 1, 1, 1)] * len(vertices),
                   [v[3:] for v in vertices], triangles, _texture(localized, b"COMMON2"))
            continue
        triangles = list(struct.iter_unpack("<3H", buffer(indices + 8)))
        attributes = {}
        for i in range(struct.unpack_from("<I", model, shape + 56)[0]):
            stream = ptr(streams + i * 4)
            count = struct.unpack_from("<I", model, stream + 40)[0]
            attributes[struct.unpack_from("<I", model, stream + 4)[0]] = list(
                struct.iter_unpack(f"<{count}f", buffer(stream + 20)))
        yield (*[attributes[i] for i in (0, 3, 4)], triangles, atlas)


def _texture(cgfx, name):
    """Resolve named textures from the corresponding CBMD slot."""
    def ptr(offset):
        return offset + struct.unpack_from("<i", cgfx, offset)[0]

    table = ptr(40)
    for index in range(struct.unpack_from("<I", cgfx, 36)[0]):
        entry = table + 36 + 16 * index
        if cgfx.startswith(name + b"\0", ptr(entry)):
            image = ptr(ptr(entry + 4) + 56)
            start = ptr(image + 12)
            data = cgfx[start:start + struct.unpack_from("<I", cgfx, image + 8)[0]]
            return _plaque_image(data) if name == b"COMMON2" else _atlas_image(data)
    raise ValueError(f"Missing CGFX texture {name!r}")


def _atlas_image(data):
    from PIL import Image
    image = Image.new("RGB", ATLAS_SIZE)
    pixels = image.load()
    for xy, (word,) in zip(_texels(*image.size), struct.iter_unpack("<H", data), strict=True):
        pixels[xy] = tuple(((word >> shift) & 15) * 17 for shift in (12, 8, 4))
    return image


def _sample_la(pixels, width, height, u, v):
    # COMMON2 uses linear filtering. Sample luminance and alpha independently.
    x = min(width - 1, max(0, u * width - 0.5))
    y = min(height - 1, max(0, (1 - v) * height - 0.5))
    x0, y0 = int(x), int(y)
    x1, y1 = min(width - 1, x0 + 1), min(height - 1, y0 + 1)
    dx, dy = x - x0, y - y0
    return tuple((a*(1-dx) + b*dx)*(1-dy) + (c*(1-dx) + d*dx)*dy
                 for a, b, c, d in zip(pixels[x0, y0], pixels[x1, y0],
                                        pixels[x0, y1], pixels[x1, y1]))


def preview(model, eye=0, size=(256, 128), localized=None):
    """Software-render the packaged mesh; the 3DS uses its own stereo camera."""
    from PIL import Image, ImageDraw

    # Fit the complete HOME frame for the VC title. Keep
    # the original width-based crop for the standalone hardware preview.
    width, height = 2 * size[0], 2 * size[1]
    view_height = 240 * width / 400
    if localized:
        view_height = min(view_height, height)
    focal = view_height / (2 * math.tan(math.radians(15)))
    camera_x = eye * PREVIEW_HALF_BASELINE
    image = Image.new("RGB", (width, height))
    draw = ImageDraw.Draw(image)
    for y in range(height):
        t = y / (height - 1)
        draw.line((0, y, width, y), fill=(int(7 + 5*t), int(15 + 9*t), int(31 + 15*t)))
    zbuffer = [float("inf")] * (width * height)

    for mesh in _geometry(model, localized):
        _draw_mesh(image, zbuffer, camera_x, focal, *mesh)
    return image.resize(size, Image.Resampling.LANCZOS)


def _draw_mesh(image, zbuffer, camera_x, focal, positions, colors, uvs, triangles, texture):
    width, height = image.size
    pixels = image.load()
    atlas = texture.load()
    projected = []
    for x, y, z in positions:
        depth = CAMERA_Z - z
        # Off-axis projection converges at Z=0. Exact eye spacing is illustrative.
        screen_x = width / 2 + (x - camera_x) * focal / depth + camera_x * focal / CAMERA_Z
        screen_y = height / 2 - (y - 1) * focal / depth
        projected.append((screen_x, screen_y, depth))

    for ia, ib, ic in triangles:
        a, b, c = positions[ia], positions[ib], positions[ic]
        ux, uy, uz = (v - u for u, v in zip(a, b))
        vx, vy, vz = (v - u for u, v in zip(a, c))
        nx, ny, nz = uy*vz - uz*vy, uz*vx - ux*vz, ux*vy - uy*vx
        cx = camera_x - (a[0] + b[0] + c[0]) / 3
        cy = 1 - (a[1] + b[1] + c[1]) / 3
        cz = CAMERA_Z - (a[2] + b[2] + c[2]) / 3
        if nx*cx + ny*cy + nz*cz <= 0:
            continue
        (x0, y0, d0), (x1, y1, d1), (x2, y2, d2) = projected[ia], projected[ib], projected[ic]
        denominator = (y1 - y2)*(x0 - x2) + (x2 - x1)*(y0 - y2)
        if abs(denominator) < 1e-8:
            continue
        left = max(0, int(math.floor(min(x0, x1, x2))))
        right = min(width - 1, int(math.ceil(max(x0, x1, x2))))
        top = max(0, int(math.floor(min(y0, y1, y2))))
        bottom = min(height - 1, int(math.ceil(max(y0, y1, y2))))
        for y in range(top, bottom + 1):
            py = y + 0.5
            for x in range(left, right + 1):
                px = x + 0.5
                w0 = ((y1 - y2)*(px - x2) + (x2 - x1)*(py - y2)) / denominator
                w1 = ((y2 - y0)*(px - x2) + (x0 - x2)*(py - y2)) / denominator
                w2 = 1 - w0 - w1
                if w0 < -1e-7 or w1 < -1e-7 or w2 < -1e-7:
                    continue
                inverse_depth = w0/d0 + w1/d1 + w2/d2
                if inverse_depth <= 0:
                    continue
                depth = 1 / inverse_depth
                offset = y * width + x
                if depth >= zbuffer[offset]:
                    continue
                weights = w0/d0/inverse_depth, w1/d1/inverse_depth, w2/d2/inverse_depth
                vertex_colors = colors[ia], colors[ib], colors[ic]
                texture_uvs = uvs[ia], uvs[ib], uvs[ic]
                u = sum(w * v[0] for w, v in zip(weights, texture_uvs))
                v = sum(w * v[1] for w, v in zip(weights, texture_uvs))
                if texture.mode == "LA":
                    luminance, alpha = _sample_la(atlas, texture.width, texture.height, u, v)
                    pixels[x, y] = tuple(round(bg + (luminance - bg) * alpha / 255)
                                         for bg in pixels[x, y])
                    continue  # Translucent material tests depth without writing it.
                tx = min(texture.width - 1, max(0, int(u * texture.width)))
                ty = min(texture.height - 1, max(0, int((1 - v) * texture.height)))
                texel = atlas[tx, ty]
                pixels[x, y] = tuple(
                    min(255, max(0, round(sum(w * color[channel] for w, color in zip(weights, vertex_colors))
                                          * texel[channel])))
                    for channel in range(3))
                zbuffer[offset] = depth
