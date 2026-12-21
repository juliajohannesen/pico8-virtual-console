"""Regenerate banner.cgfx-header (maintainers only, not run during builds).

With Python 3.13, Pillow and gltflib 1.0.13, check out skyfloogle/pycgfx
at 6c2e0cd53a5f4c3265b9aa9a1f30806f8291116e and run
PYTHONPATH=/path/to/pycgfx python3 aux/cia/make_banner_header.py

The prefix includes all geometry, shading, material and skeleton data.
Only the screen and cartridge sticker vary per build.
"""
from math import cos, sin, radians, hypot
from pathlib import Path
import struct

from banner import ATLAS_SIZE, SCREEN, LABEL, LOGO

# Local coordinates are right, up, towards the viewer. HOME's reference
# camera is at (0, 1, 44.786) with a 30 degree vertical field of view.
PLUM = (85, 57, 102)
AUBERGINE = (65, 43, 75)
MAUVE = (111, 77, 91)
EDGE = (147, 106, 132)
SHADOW = (42, 30, 55)
BLACK = (10, 8, 17)
SLATE = (174, 169, 187)
STONE = (193, 189, 204)
GRIP = (84, 81, 103)
BRASS = (230, 177, 99)
WHITE_UV = (224.5 / ATLAS_SIZE[0], 1 - 32.5 / ATLAS_SIZE[1])
# Fit the complete composition between HOME's status strip and lower controls.
SCALE = 0.75
OFFSET = (0.0, 1.0, 0.0)


def transform(origin, yaw=0, pitch=0, roll=0):
    a, b, c = map(radians, (yaw, pitch, roll))

    def apply(point):
        x, y, z = point
        x, y = x*cos(c) - y*sin(c), y*cos(c) + x*sin(c)
        y, z = y*cos(b) - z*sin(b), z*cos(b) + y*sin(b)
        x, z = x*cos(a) + z*sin(a), z*cos(a) - x*sin(a)
        return tuple(offset + SCALE * (local + center)
                     for offset, local, center in zip(OFFSET, (x, y, z), origin))
    return apply


def ring(center, width, height, radius, steps=3):
    """Counterclockwise rounded rectangle, or circle when both spans are 2r."""
    x, y, z = center
    dx, dy = width/2 - radius, height/2 - radius
    assert min(dx, dy) >= -1e-8
    points = []
    for i, (sx, sy) in enumerate(((1, 1), (-1, 1), (-1, -1), (1, -1))):
        for j in range(steps + 1):
            if j == steps and (dx if i % 2 == 0 else dy) < 1e-8:
                continue
            angle = radians(90 * (i + j/steps))
            points.append((x + sx*dx + radius*cos(angle), y + sy*dy + radius*sin(angle), z))
    return points


def unit(vector):
    length = hypot(*vector)
    return tuple(t/length for t in vector)


def delta(a, b):
    return tuple(v-u for u, v in zip(a, b))


def cross(a, b):
    x, y, z = a
    i, j, k = b
    return (y*k - z*j, z*i - x*k, x*j - y*i)


class Mesh:
    def __init__(self):
        self.vertices = []
        self.indices = []
        self.place = transform((0, 0, 0))

    def face(self, points, color, uv=None):
        # Split vertices at creases. Bake a soft key and cool fill into
        # vertex colors so the hardware needs no external scene lights.
        points = [self.place(p) for p in points]
        a, b, c = points[:3]
        nx, ny, nz = unit(cross(delta(a, b), delta(a, c)))
        light = max(0, -0.45*nx + 0.72*ny + 0.53*nz)
        rim = max(0, 0.85*nx + 0.4*ny - 0.3*nz)
        shade = 0.49 + 0.66*light + 0.19*rim
        rgb = tuple(min(1, value*shade/255) for value in color)
        base = len(self.vertices)
        for index, point in enumerate(points):
            texcoord = uv[index] if uv else WHITE_UV
            tint = (1, 1, 1) if uv else rgb
            self.vertices.append((point, (nx, ny, nz), (*tint, 1), texcoord))
        for index in range(2, len(points)):
            self.indices.extend((base, base + index - 1, base + index))

    def band(self, back, front, color, panels=None, prints=None):
        """Bridge equal contours. Straight edges can have molded detail."""
        assert len(front) == len(back)
        for i in range(len(back)):
            quad = (back[i-1], back[i], front[i], front[i-1])
            if panels and i in panels:
                self.flutes(quad, color, **panels[i])
            elif prints and i in prints:
                # Partition the panel so the print is flush and shares edges
                # with the plastic, without overlapping faces or a depth bias.
                patch, region = prints[i]
                self.band(quad, patch, color)
                self.face(patch, color, sticker(patch, region))
            else:
                self.face(quad, color)

    def solid(self, back, color, bands, texture):
        self.face(back[::-1], color)
        for front, *finish in bands:
            self.band(back, front, *finish)
            back = front
        self.cap_start = len(self.vertices), len(self.indices)
        self.face(back, color, texture)

    def flutes(self, quad, color, center, count, spacing, width, height,
               depth, bevel, wall, floor, turn=False, relief=None):
        """Cut a row of beveled slots into a planar quad, keeping it watertight.

        The two long side strips fan out from the original corners so
        the adjoining faces do not need extra vertices along their edges.
        """
        u = unit(delta(quad[0], quad[1]))
        normal = unit(cross(u, delta(quad[0], quad[3])))
        v = cross(normal, u)
        if turn:
            quad = quad[1:] + quad[:1]
            u, v = v, tuple(-t for t in u)

        def rectangle(y, inset, z):
            dx, dy = width/2 - inset, height/2 - inset
            return [tuple(c + i*x + j*(y+offset) + k*z
                          for c, i, j, k in zip(center, u, v, normal))
                    for x, offset in ((-dx, -dy), (dx, -dy), (dx, dy), (-dx, dy))]

        left, right = quad[:2]
        for i in range(count):
            y = (i - (count-1)/2) * spacing
            opening = rectangle(y, 0, 0)
            base = rectangle(y, bevel, depth)
            self.band(opening, base, wall)
            if relief:
                self.flutes(base, floor, **relief)
            else:
                self.face(base, floor)
            a, b, c, d = opening
            self.face((left, right, b, a), color)
            self.face((quad[0], a, d), color)
            self.face((quad[1], c, b), color)
            if i:
                self.face((quad[0], left, a), color)
                self.face((quad[1], b, right), color)
            left, right = d, c
        self.face((left, right, quad[2], quad[3]), color)
        self.face((quad[0], left, quad[3]), color)
        self.face((quad[1], quad[2], right), color)


def sticker(points, region):
    """Map a cap to its atlas region, inset half a texel at each edge."""
    left, top, width, height = region
    xs, ys, _ = zip(*points)
    return [((left + 0.5 + (width-1)*(x-min(xs))/(max(xs)-min(xs))) / ATLAS_SIZE[0],
             1 - (top + 0.5 + (height-1)*(max(ys)-y)/(max(ys)-min(ys))) / ATLAS_SIZE[1])
            for x, y, _ in points]


def television(mesh):
    mesh.place = transform((5.10, 0.08, -0.35), yaw=-32, pitch=6)

    def contour(z, w, h, r):
        return ring((0, 0, z), w, h, r, steps=1)

    # The narrower tube housing steps out to a deep front casing. Model
    # the three roof vents and the louvres in the exposed right wall.
    vents = {
        2: dict(center=(0, 6.48, -6.62), count=3, spacing=1.14, width=8.6,
                height=0.67, depth=-0.52, bevel=0.09, wall=SHADOW, floor=BLACK),
        0: dict(center=(8.06, 2.6, -6.62), count=5, spacing=0.82, width=4.45,
                height=0.49, depth=-0.42, bevel=0.07, wall=SHADOW, floor=BLACK),
    }
    screen = contour(-0.48, 12.4, 12.4, 0.24)
    # Flat panels with one chamfer per corner. The deep stepped bezel
    # overhangs the lower tube housing and ends at the welded screen.
    mesh.solid(contour(-11.4, 12.8, 10.8, 0.48), AUBERGINE, [
        (contour(-9.85, 16.12, 12.96, 0.65), AUBERGINE),
        (contour(-3.45, 16.12, 12.96, 0.65), PLUM, vents),
        (contour(-3.45, 16.58, 14.68, 0.72), SHADOW),
        (contour(-3.10, 17.06, 15.16, 0.85), PLUM),
        (contour(-0.24, 17.06, 15.16, 0.85), PLUM),
        (contour(0.28, 16.40, 14.50, 0.62), EDGE),
        (contour(0.28, 13.60, 13.60, 0.42), MAUVE),
        (screen, SHADOW),
    ], sticker(screen, SCREEN))


def cartridge(mesh):
    # Offset the thinner case left to retain the original projected span.
    place = transform((-10.53, 0.55, 3.80), yaw=38, pitch=12, roll=2)
    # Halve all relief and shell depth about the front face before
    # rotation, so face normals and baked lighting follow the new bevels.
    mesh.place = lambda p: place((p[0], p[1], 1.15 + (p[2] - 1.15) / 2))

    def outline(z, inset):
        # The demo cartridges have a clipped lower right corner.
        points = ring((0, 0, z), 9.6-2*inset, 12.4-2*inset, 0.55-inset, 2)
        x, y = 4.8-inset, -6.2+inset
        cut = 1.17 - 0.5*inset
        points[-3:] = [(x-cut, y, z), (x-0.47*cut, y+0.47*cut, z), (x, y+cut, z)]
        return points

    def sticker_edge(z, size, radius):
        return ring((0, 0.55, z), size, size, radius, 2)

    contacts = dict(center=(0, -4.57, 0.93), count=9, spacing=0.66, width=1.15,
                    height=0.48, depth=0.13, bevel=0.04, wall=BRASS, floor=BRASS, turn=True)
    details = {
        9: dict(center=(0, -4.57, 1.15), count=1, spacing=0, width=6.54,
                height=1.61, depth=-0.22, bevel=0.12, wall=GRIP, floor=SHADOW, relief=contacts),
    }
    # Upper-left shell, above the sticker. Follow the top panel winding.
    logo = [(3.00, 5.94, 1.15), (-3.44, 5.94, 1.15),
            (-3.44, 4.42, 1.15), (3.00, 4.42, 1.15)]
    label = sticker_edge(0.92, 6.80, 0.12)
    mesh.solid(outline(-1.65, 0.24), GRIP, [
        (outline(-1.42, 0), SLATE),
        (outline(-0.44, 0), GRIP),
        (outline(-0.36, 0.09), SHADOW),
        (outline(-0.18, 0.09), SHADOW),
        (outline(-0.10, 0), STONE),
        (outline(0.92, 0), SLATE),
        (outline(1.10, 0.10), STONE),
        (outline(1.15, 0.20), STONE),
        (sticker_edge(1.15, 7.45, 0.34), SLATE, details, {3: (logo, LOGO)}),
        (sticker_edge(1.00, 7.19, 0.24), GRIP),
        (label, BLACK),
    ], sticker(label, LABEL))


def generate():
    import gltflib
    from PIL import Image
    from main import convert_gltf, write
    from cgfx.dict import DictInfo
    from cgfx.mtob import FragmentShader, TexInfo
    from cgfx.primitives import IndexStream, VertexStream, VertexAttributeUsage
    from cgfx.shared import Vector3
    from cgfx.swizzler import to_txob
    from cgfx.txob import ReferenceTexture

    mesh = Mesh()
    television(mesh)
    cartridge(mesh)

    gltf = gltflib.GLTF(model=gltflib.GLTFModel(
        scene=0, scenes=[gltflib.Scene(nodes=[0])],
        nodes=[gltflib.Node(name="hardware", mesh=0)],
        meshes=[gltflib.Mesh(name="banner", primitives=[
            gltflib.Primitive(attributes=gltflib.Attributes(), material=0)])],
        materials=[gltflib.Material(name="plastic", alphaMode="OPAQUE")]))
    scene = convert_gltf(gltf)
    model = scene.data.models["COMMON"]
    shape = model.shapes.data.contents[0]
    axes = list(zip(*(position for position, *_ in mesh.vertices)))
    shape.oriented_bounding_box.center_pos = Vector3(*((min(a) + max(a))/2 for a in axes))
    shape.oriented_bounding_box.bb_size = Vector3(*(max(a) - min(a) for a in axes))
    primitive = shape.primitive_sets.data.contents[0].primitives.data.contents[0]
    indices = IndexStream()
    indices.data_type = 0x1403  # GL_UNSIGNED_SHORT
    indices.face_data = struct.pack(f"<{len(mesh.indices)}H", *mesh.indices)
    primitive.index_streams.add(indices)
    primitive.buffer_objects.add(0)
    usage = VertexAttributeUsage
    for kind, values in zip((usage.Position, usage.Normal, usage.Color, usage.TextureCoordinate0),
                            zip(*mesh.vertices)):
        stream = VertexStream()
        stream.usage = kind
        stream.components_count = len(values[0])
        pack = struct.Struct(f"<{stream.components_count}f").pack
        stream.vertex_stream_data = b"".join(pack(*v) for v in values)
        shape.vertex_attributes.add(stream)

    scene.data.lights = DictInfo()
    scene.data.scenes = DictInfo()
    scene.data.lookup_tables = DictInfo()
    texture = to_txob(Image.new("RGBA", ATLAS_SIZE))
    texture.name = "atlas"
    scene.data.textures.add(texture.name, texture)
    material = model.materials["plastic"]
    material.flags = 0
    material.fragment_shader = FragmentShader()
    stage = material.fragment_shader.texture_combiners[0]
    stage.src_rgb = stage.src_alpha = 0x030  # vertex color times texture unit 0
    stage.combine_rgb = stage.combine_alpha = 1
    material.used_texture_coordinates_count = 1
    material.texture_mappers[0] = TexInfo(ReferenceTexture(texture))

    data = write(scene)
    imag = data.index(b"IMAG")
    # Follow the relative data pointer of the final PixelBasedImage.
    start = texture.pixel_based_image.offset + 12
    start += struct.unpack_from("<i", data, start)[0]
    assert len(data) <= 0x80000 and data[start:] == bytes(ATLAS_SIZE[0] * ATLAS_SIZE[1] * 2 + 8)
    # Include the IMAG header itself in its section size.
    return data[:imag + 4] + (len(data) - imag).to_bytes(4, "little") + data[imag + 8:start]


if __name__ == "__main__":
    Path(__file__).with_name("banner.cgfx-header").write_bytes(generate())
