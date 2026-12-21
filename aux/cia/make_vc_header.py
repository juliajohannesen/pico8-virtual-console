"""Maintainer only: python3 aux/cia/make_vc_header.py EXTRACTED_CBMD_DIR

Use the original USA English VC files as a matched pair. Keep DATA in place
so the title material (including hashes), lighting, skeleton, dictionaries
and animation bindings retain their original relative addresses. Rebuild
IMAG without the original hardware or game artwork. Normal builds use only
the resulting two headers, common2.la8 and the generated atlas.
"""
import hashlib
import math
from pathlib import Path
import struct
import sys

from banner import CAMERA_Z
from make_banner_header import Mesh, cartridge, television

HERE = Path(__file__).parent


def fit_hardware(cart, tv, title):
    """Center the projected span at the hardware-tested 91% scale."""
    points = [vertex[0] for mesh in (cart, tv) for vertex in mesh.vertices]
    slope = max(x / (CAMERA_Z - z) for x, y, z, u, v in title)
    # Freeze the original plaque fit and vertical placement. Refitting
    # thinner shells would also enlarge the screen and the spin envelope.
    scale = 0.8827446320658766 * 0.91
    dy = 2.3028198945950056

    # Recenter between the new limiting rays. The asymmetric depths make
    # the original horizontal offset slightly inaccurate after scaling.
    low, high = 0, slope
    for _ in range(32):
        ray = (low + high) / 2
        left = max(-x + ray*z for x, y, z in points)
        right = max(x + ray*z for x, y, z in points)
        if scale * (left + right) > 2 * CAMERA_Z * ray:
            low = ray
        else:
            high = ray
    return scale, scale * (left - right) / 2, dy


def generate(source):
    common = (source / 'banner-slot-0.cgfx').read_bytes()
    locale = (source / 'banner-slot-10.cgfx').read_bytes()
    if (hashlib.sha256(common).hexdigest() !=
            '6d84e156492a6cc0fbd6dd5c5d204042d8371d4ed4d6bb75ea105ee3331912b8' or
            hashlib.sha256(locale).hexdigest() !=
            'e797e0be9b2a9c6098cf194de91b419fde5bbd681697de4bf375b1b179b714d1' or
            locale[384:] != (HERE / 'common2.la8').read_bytes()):
        raise ValueError('Expected the original Galaga common and USA English CGFX pair')

    def ptr(offset):
        return offset + struct.unpack_from('<i', common, offset)[0]

    imag = 20 + struct.unpack_from('<I', common, 24)[0]
    data = bytearray(common[:imag])

    def put(offset, *values):
        struct.pack_into(f'<{len(values)}i', data, offset, *values)

    def entry(table, index):
        return ptr(ptr(table) + 40 + 16 * index)

    cmdl = entry(32, 0)
    # Keep the registered COMMON animation and its one-turn RootM yaw.
    # This cancels HOME's idle turn while allowing the microphone response.
    animation = entry(28 + 9*8 + 4, 0)
    members = animation + 28
    root = entry(members, 0)
    flags, = struct.unpack_from('<I', common, root)
    if (animation != 0x4a5c or common[animation:animation+4] != b'CANM' or
            root != 0x4ad0 or not common.startswith(b'RootM\0', ptr(root + 4)) or
            flags != 0x03ef0000 or ptr(root + 36) != 0x4b0c):
        raise ValueError('Unexpected COMMON RootM transform')

    # These absolute Y curves include the original hardware's bind pose.
    # Geometry encodes the neutral placement. Lower the cartridge and
    # halve its lift. Lower both tracks to reduce status overlap on
    # spins. Larger shifts closed the gap above the moving plaque.
    spin_margin = 0.5
    for index, name in enumerate((b'NES2', b'TV_00'), 1):
        member = entry(members, index)
        curve = ptr(member + 52)
        segment = ptr(curve + 20)
        if (not common.startswith(name + b'\0', ptr(member + 4)) or
                struct.unpack_from('<I', common, member) != (0x02ff0000,) or
                struct.unpack_from('<ffIII', common, curve) != (0, 600, 0, 4, 1) or
                struct.unpack_from('<ffII', common, segment) != (0, 600, 0x68, 5)):
            raise ValueError(f'Unexpected {name!r} Y curve')
        # UnifiedHermite96 keys contain three floats: frame, value, slope.
        first = segment + 24
        baseline, = struct.unpack_from('<f', common, first)
        for key in range(5):
            offset = first + 12*key
            value, slope = struct.unpack_from('<2f', common, offset)
            y = value - baseline
            if name == b'NES2':
                y = 0.5 * y - 0.6
                slope *= 0.5
            struct.pack_into('<2f', data, offset, y - spin_margin, slope)

    bones = ptr(cmdl + 224) + 28
    title = entry(bones, 5)
    for i in (2, 3, 4):
        bone = entry(bones, i)
        data[bone+4:bone+8] = common[title+4:title+8]
        # Copy only the identity transforms. Keep the hardware free to
        # turn with RootM. The title alone uses Y-axis billboarding.
        data[bone+32:bone+212] = common[title+32:title+212]

    # Share the single-sampler opaque COMMON5 across all hardware. Keep
    # its depth, blend, stencil and operations hash. Use recovery vertex
    # modulation and clear just the obsolete shading and combiner hashes.
    plastic = entry(cmdl + 192, 3)
    put(plastic + 24, 0)
    shader = ptr(plastic + 648)
    put(shader + 48, 0x00300030)
    put(shader + 60, 0x00010001)
    put(plastic + 672, 0)
    put(plastic + 712, 0)

    cart, tv = Mesh(), Mesh()
    cartridge(cart)
    television(tv)
    title_shape = ptr(ptr(cmdl + 200) + 12)
    title_stream = ptr(ptr(title_shape + 60))
    start = ptr(title_stream + 24)
    quad = list(struct.iter_unpack('<5f', common[start:start+80]))
    scale, dx, dy = fit_hardware(cart, tv, quad)
    # Give the TV's front cap to the original monitor mesh.
    v, t = tv.cap_start
    screen = Mesh()
    screen.vertices, tv.vertices = tv.vertices[v:], tv.vertices[:v]
    screen.indices, tv.indices = [i-v for i in tv.indices[t:]], tv.indices[:t]
    buffers = []
    for index, hardware in enumerate((cart, tv, screen)):
        mesh = ptr(ptr(cmdl + 184) + index*4)
        put(mesh + 28, 3)
        shape = ptr(ptr(cmdl + 200) + index*4)
        group = ptr(ptr(shape + 48))
        primitive = ptr(ptr(group + 16))
        indices = ptr(ptr(primitive + 4))
        put(indices, 0x1403)
        buffers.append((indices + 8, struct.pack(f'<{len(hardware.indices)}H', *hardware.indices)))

        positions, normals, colors, uv = zip(*hardware.vertices)
        positions = [(scale*x + dx, scale*y + dy, scale*z) for x, y, z in positions]
        axes = list(zip(*positions))
        center = [(min(a) + max(a))/2 for a in axes]
        size = [max(a) - min(a) for a in axes]
        struct.pack_into('<15f', data, ptr(shape + 28) + 4, *center,
                         1, 0, 0, 0, 1, 0, 0, 0, 1, *size)
        # Clear the retired interleaved buffer pointer before replacing
        # the attribute table. Its old IMAG bytes are no longer present.
        put(ptr(ptr(shape + 60)) + 20, 0, 0)
        table = len(data)
        put(shape + 56, 4, table - (shape + 60))
        data.extend(bytes(16))
        for j, (usage, values) in enumerate(zip((0, 1, 3, 4), (positions, normals, colors, uv))):
            stream = len(data)
            put(table + j*4, stream - (table + j*4))
            count = len(values[0])
            data.extend(struct.pack('<11IfI', 0x40000001, usage, *([0]*7), 0x1406, count, 1, 0))
            pack = struct.Struct(f'<{count}f').pack
            buffers.append((stream + 20, b''.join(pack(*value) for value in values)))

    group = ptr(ptr(title_shape + 48))
    primitive = ptr(ptr(group + 16))
    indices = ptr(ptr(primitive + 4))
    # HOME's lower controls cast a shadow starting at row 216. Intersect
    # the reference camera ray one pixel above that with the title plane.
    # Round toward the interior and move the bounds with the quad.
    focal = 120 / math.tan(math.radians(15))
    bottom = 1 - (215 - 120) * (CAMERA_Z - quad[0][2]) / focal
    step = 2.0 ** (math.frexp(bottom)[1] - 24)
    shift = math.ceil(bottom / step) * step - min(vertex[1] for vertex in quad)
    box_y = ptr(title_shape + 28) + 8
    struct.pack_into('<f', data, box_y, struct.unpack_from('<f', common, box_y)[0] + shift)
    vertices = b''.join(struct.pack('<5f', x, y + shift, z, u, v) for x, y, z, u, v in quad)
    buffers.extend([(indices + 8, common[ptr(indices+12):ptr(indices+12)+6]), (title_stream + 20, vertices)])

    data.extend(bytes((-len(data)-8) % 128))
    imag = len(data)
    put(24, imag - 20)
    data.extend(b'IMAG' + bytes(4))

    def buffer(offset, payload):
        data.extend(bytes(-len(data) % 128))
        put(offset, len(payload), len(data) - (offset + 4))
        data.extend(payload)

    for offset, payload in buffers:
        buffer(offset, payload)

    # Keep the original texture dictionary and all named references valid.
    # Unused textures receive the same small placeholder as COMMON2.
    placeholder = entry(40, 1)
    image = ptr(placeholder + 56)
    for i in (0, 1, 2, 4):
        texture = entry(40, i)
        target = ptr(texture + 56)
        data[texture+24:texture+56] = common[placeholder+24:placeholder+56]
        data[target:target+32] = common[image:image+32]
        buffer(target + 8, common[ptr(image+12):ptr(image+12)+32])
    atlas = entry(40, 3)
    put(atlas + 24, 128, 256, 0, 0, 1, 0, 0, 4)
    target = ptr(atlas + 56)
    put(target, 128, 256)
    put(target + 20, 16)
    buffer(target + 8, bytes(65536))
    put(12, len(data))
    put(imag + 4, len(data) - imag)
    return data[:-65536], locale[:384]


if __name__ == '__main__':
    model, localized = generate(Path(sys.argv[1]))
    (HERE / 'vc.cgfx-header').write_bytes(model)
    (HERE / 'vc-ue.cgfx-header').write_bytes(localized)
