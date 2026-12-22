"""Check packaged banners with python3 tests/cia_banner.py BUILD_DIR after
building cia and runtime-cia. No devkitpro or external unpacker required.
Pillow enables packaged-icon checks. Add --previews to render full stereo views.
"""
import argparse
from collections import defaultdict
import hashlib
import math
from pathlib import Path
import struct
import sys
import wave


def u32(blob, offset):
    return struct.unpack_from("<I", blob, offset)[0]


def lz11(data):
    assert data[0] == 0x11
    size = u32(data, 0) >> 8
    assert 0 < size <= 0x80000
    stream = iter(data[4:])
    out = bytearray()
    while len(out) < size:
        flags = next(stream)
        for bit in range(7, -1, -1):
            if len(out) == size:
                break
            first = next(stream)
            if not flags & (1 << bit):
                out.append(first)
                continue
            code = first >> 4
            if code < 2:
                word = first & 15
                for _ in range(code + 1):
                    word = (word << 8) | next(stream)
                length = (word >> 4) + (17 if code == 0 else 273)
            else:
                word, length = first, code + 1
            distance = ((word & 15) << 8) + next(stream) + 1
            for _ in range(length):
                out.append(out[-distance])
    assert len(out) == size
    return bytes(out)


def extract_exefs(cia):
    # Our unencrypted single-content CIA. Locate ExeFS through the NCCH
    # header, so finding an unrelated CBMD magic string cannot pass.
    ncch = sum((u32(cia, off) + 63) & ~63 for off in (0, 8, 12, 16))
    assert cia[ncch + 256:ncch + 260] == b"NCCH"
    exefs = ncch + 512 * u32(cia, ncch + 0x1A0)
    entries = {}
    for i in range(10):
        name, offset, length = struct.unpack_from("<8sII", cia, exefs + i * 16)
        start = exefs + 512 + offset
        entries[name.rstrip(b"\0")] = cia[start:start + length]
    assert u32(entries[b"icon"], 0x2028) & 4  # SMDH allow3d
    return entries


def check_memory_mappings(cia):
    # Emulators may map DSP memory regardless; a console faults in ndspInit
    # unless the exheader's kernel capabilities ask for it.
    ncch = sum((u32(cia, off) + 63) & ~63 for off in (0, 8, 12, 16))
    for region in (0x400, 0x800):  # access control info, then its signed limit
        caps = struct.unpack_from("<28I", cia, ncch + region + 0x170)
        pages = [cap & 0x1FFFFF for cap in caps if cap >> 21 == 0x7FC]
        # Pairs of start/end pages. Bit 20 marks read-only on the start page
        # and normal memory rather than I/O on the end page.
        assert (0x1FF00, 0x1FF80) in zip(pages[::2], pages[1::2]), "DSP memory is not mapped"
        assert (0x11F000, 0x11F600) in zip(pages[::2], pages[1::2]), "VRAM is not mapped"


def extract_banner(cia):
    entries = extract_exefs(cia)
    banner = entries[b"banner"]
    assert banner[:4] == b"CBMD"
    slots = {i: pos for i, pos in enumerate(struct.unpack_from("<14I", banner, 8)) if pos}
    assert set(slots) in ({0}, {0, 10}) and slots[0] == 0x88
    audio = u32(banner, 0x84)
    assert banner[audio:audio + 4] == b"CWAV"
    ends = list(slots.values())[1:] + [audio]
    assert all(start < end for start, end in zip(slots.values(), ends))
    models = {slot: lz11(banner[start:end]) for (slot, start), end in zip(slots.items(), ends)}
    return models, banner[audio:]


MENU_ICON_NAMES = ("icon_resume_00.bclim", "icon_reset_00.bclim", "icon_save_00.bclim")


def parse_romfs(image):
    """Parse a level-3 RomFS image into a {path: bytes} dictionary."""
    assert len(image) >= 0x28 and u32(image, 0) == 0x28, "RomFS header missing"
    header = struct.unpack_from("<10I", image, 0)
    dir_offset, dir_size = header[3], header[4]
    file_offset, file_size = header[7], header[8]
    file_data_offset = header[9]
    directories = image[dir_offset:dir_offset + dir_size]
    files = image[file_offset:file_offset + file_size]
    assert len(directories) == dir_size and len(files) == file_size

    def directory_entry(offset):
        assert offset + 0x18 <= len(directories), "directory entry out of range"
        _parent, sibling, child, first_file, _hash, name_length = struct.unpack_from(
            "<6I", directories, offset
        )
        assert offset + 0x18 + name_length <= len(directories), "directory name out of range"
        name = directories[offset + 0x18:offset + 0x18 + name_length].decode("utf-16-le")
        return name, sibling, child, first_file

    result = {}
    visited = set()

    def walk(directory, prefix):
        assert directory not in visited, "directory tree loops"
        visited.add(directory)
        _name, _sibling, child, file = directory_entry(directory)
        seen_files = set()
        while file != 0xFFFFFFFF:
            assert file not in seen_files and file + 0x20 <= len(files), "file entry out of range"
            seen_files.add(file)
            parent, sibling, data_offset, size, _hash, name_length = struct.unpack_from(
                "<IIQQII", files, file
            )
            assert parent == directory, "file entry belongs to another directory"
            assert file + 0x20 + name_length <= len(files), "file name out of range"
            name = files[file + 0x20:file + 0x20 + name_length].decode("utf-16-le")
            start = file_data_offset + data_offset
            assert start + size <= len(image), "file data out of range"
            result[prefix + name] = image[start:start + size]
            file = sibling
        seen_directories = set()
        while child != 0xFFFFFFFF:
            assert child not in seen_directories, "directory sibling chain loops"
            seen_directories.add(child)
            name, sibling, _child, _first_file = directory_entry(child)
            walk(child, f"{prefix}{name}/")
            child = sibling

    walk(0, "")
    return result


def extract_cia_romfs(cia):
    """Extract the level-3 RomFS files from an unencrypted NCCH RomFS section."""
    ncch = sum((u32(cia, off) + 63) & ~63 for off in (0, 8, 12, 16))
    romfs = ncch + 512 * u32(cia, ncch + 0x1B0)
    size = 512 * u32(cia, ncch + 0x1B4)
    section = cia[romfs:romfs + size]
    assert section[:4] == b"IVFC" and u32(section, 4) == 0x10000, "NCCH RomFS header missing"
    master_hash_size = u32(section, 8)
    block_size = 1 << u32(section, 0x4C)
    level3_offset = (0x60 + master_hash_size + block_size - 1) & ~(block_size - 1)
    level3_size = struct.unpack_from("<Q", section, 0x44)[0]
    assert 0 < level3_size <= len(section) - level3_offset, "RomFS level 3 out of range"
    return parse_romfs(section[level3_offset:level3_offset + level3_size])


def extract_3dsx_romfs(dsx):
    """Extract the level-3 RomFS files embedded in a 3DSX."""
    (magic, header_size, _reloc_size, _version, _flags, _code, _rodata, _data,
     _bss, _smdh_offset, _smdh_size, romfs_offset) = struct.unpack_from(
        "<4sHHIIIIIIIII", dsx, 0
    )
    assert magic == b"3DSX" and header_size >= 0x2C and romfs_offset > 0, "3DSX RomFS missing"
    return parse_romfs(dsx[romfs_offset:])


def check_menu_icons(files, directory):
    """Verify all three runtime menu icons match the files in directory."""
    directory = Path(directory)
    for name in MENU_ICON_NAMES:
        path = f"game/{name}"
        assert path in files, f"RomFS is missing {path}"
        assert files[path] == (directory / name).read_bytes(), (
            f"RomFS {path} differs from {directory / name}"
        )


def extract_slots(cia):
    return extract_banner(cia)[0]


def check_icon(cia, source_png):
    """The packaged RGB565 icon must retain the exact official VC frame."""
    from PIL import Image

    smdh = extract_exefs(cia)[b"icon"]
    assert smdh[:4] == b"SMDH" and len(smdh) == 0x36C0
    with Image.open(source_png) as source:
        pixels = source.convert("RGB").load()
    for y in range(48):
        for x in range(48):
            if not (x < 4 or x >= 44 or y < 4 or y >= 44):
                continue
            tile = (y // 8 * 6 + x // 8) * 64
            morton = sum((((x >> bit) & 1) + 2 * ((y >> bit) & 1)) << (2 * bit)
                         for bit in range(3))
            actual, = struct.unpack_from("<H", smdh, 0x24C0 + 2 * (tile + morton))
            r, g, b = pixels[x, y]
            expected = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
            assert actual == expected, f"VC icon frame changed at {x},{y}"


def check_capture(directory):
    assets = Path(__file__).resolve().parents[1] / "aux/cia"
    with wave.open(str(assets / "pico8-startup-22050.wav"), "rb") as sound:
        assert sound.getparams()[:4] == (1, 2, 22050, 11362)
        mono = sound.readframes(11362)
    # Even without the full recording, restoring only silence must reproduce
    # the digest of the original SDL output, including all 178176 frames.
    raw = bytes(30681 * 2) + mono + bytes((178176 - 42043) * 2)
    assert hashlib.sha256(raw).hexdigest() == "c23e073e459aaaacd1ff971ce2148d9c2a7ccd44f1ac39b677c6a0fffa3d4fca"
    if (directory / "startup.raw").exists():
        assert raw == (directory / "startup.raw").read_bytes()
        print("Verified original startup.raw, frames [30681, 42043), only silence removed")
    samples = struct.unpack("<11362h", mono)
    assert not any(samples[:64]) and samples[64]
    assert not any(samples[-256:]) and samples[-257]
    assert max(map(abs, samples)) == 8833
    with wave.open(str(assets / "pico8-startup.wav"), "rb") as sound:
        assert sound.getparams()[:4] == (2, 2, 24000, 12367)
        stereo = sound.readframes(12367)
    # Independently check each converted frame using the reduced rate ratio.
    assert len(stereo) == 12367 * 4
    for frame, (left, right) in enumerate(struct.iter_unpack("<hh", stereo)):
        index, phase = divmod(frame * 147, 160)
        a, b = samples[index], samples[min(index + 1, len(samples) - 1)]
        assert left == right == ((160 - phase) * a + phase * b + 80) // 160
    return stereo


def check_hover(cwav, stereo):
    # Match the retail PCM16 block layout, including reserved bytes and
    # reference bases. WAV is interleaved, CWAV stores one plane per channel.
    assert struct.unpack_from("<4sHHIII", cwav) == (b"CWAV", 0xfeff, 64, 0x02010000, len(cwav), 2)
    info_type, info, info_size, data_type, data, data_size = struct.unpack_from("<6I", cwav, 20)
    assert (info_type, info, info_size, data_type, data) == (0x7000, 64, 96, 0x7001, 160)
    assert not any(cwav[44:info]) and data + data_size == len(cwav)
    assert struct.unpack_from("<4sII", cwav, info) == (b"INFO", info_size, 1)  # PCM16, loop=0
    assert struct.unpack_from("<4sI", cwav, data) == (b"DATA", data_size)
    rate, start, frames, reserved, count = struct.unpack_from("<5I", cwav, info+12)
    assert (rate, start, frames, reserved, count) == (24000, 0, 12367, 0, 2)
    assert 0.2 <= frames / rate <= 2
    table = info + 28
    records = table + 4 + 8 * count
    end = records + 20 * count
    assert end <= data and not any(cwav[end:data])
    left, right = zip(*struct.iter_unpack("<hh", stereo))
    cursor = data + 32
    assert not any(cwav[data+8:cursor])
    for i, samples in enumerate((left, right)):
        kind, offset = struct.unpack_from("<II", cwav, table + 4 + 8*i)
        channel = table + offset
        assert kind == 0x7100 and channel == records + 20*i
        kind, offset, codec, extra, reserved = struct.unpack_from("<IIIiI", cwav, channel)
        assert (kind, codec, extra, reserved) == (0x1f00, 0, -1, 0)
        # Only the first plane is 32-byte aligned. The second follows
        # immediately after the last PCM16 sample, even for odd frame counts.
        assert data + 8 + offset == cursor
        pcm = cwav[cursor:cursor + frames*2]
        assert pcm == struct.pack(f"<{frames}h", *samples)
        cursor += len(pcm)
        peak = max(map(abs, samples))
        rms = math.sqrt(sum(s*s for s in samples) / frames)
        assert 1000 < rms < 8000 and peak < 24000 and samples[0] == samples[-1]
        print(f"  CWAV channel {i}: PCM16 {rate} Hz, {frames} frames, no loop, peak {peak}, RMS {rms:.1f}")
    assert cursor == len(cwav)


def extract_model(cia):
    slots = extract_slots(cia)
    assert set(slots) == {0}
    return slots[0]


def check_solids(positions, normals, triangles, scale):
    """Weld split shading vertices, then check every connected shell."""
    edges = set()
    neighbors = defaultdict(set)
    volume = defaultdict(float)
    for tri in triangles:
        a, b, c = (positions[i] for i in tri)
        x, y, z = (v - u for u, v in zip(a, b))
        i, j, k = (v - u for u, v in zip(a, c))
        cross = (y*k - z*j, z*i - x*k, x*j - y*i)
        area2 = math.hypot(*cross)
        assert area2 > 1e-7, "zero area triangle"
        for index in tri:
            assert sum(n*v for n, v in zip(normals[index], cross)) > 0.98 * area2
        # Signed sum of tetrahedra with the origin as the fourth point.
        volume[a] += sum(u*v for u, v in zip(a, cross)) / 6
        for start, end in ((a, b), (b, c), (c, a)):
            assert (start, end) not in edges
            edges.add((start, end))
            neighbors[start].add(end)
    assert all((b, a) in edges for a, b in edges), "open or miswound mesh"

    shells = []
    while neighbors:
        pending = {next(iter(neighbors))}
        points = set()
        while pending:
            point = pending.pop()
            points.add(point)
            pending.update(neighbors.pop(point) - points)
        enclosed = sum(volume[p] for p in points)
        assert enclosed > 0.0001, "flat or inverted component"
        shells.append((enclosed, points))

    # Vents, logo and contacts must be integrated into their shells.
    # Any separate deck, controller, buttons or floating decals must fail.
    assert len(shells) == 2, "expected the CRT and cartridge"
    tv, cart = sorted(shells, reverse=True)
    assert tv[0] > 840 * scale**3 and 60 * scale**3 < cart[0] < 70 * scale**3
    assert min(x for x, _, _ in tv[1]) > max(x for x, _, _ in cart[1])
    return tv[1], cart[1]


def check_subject(points, cap, normals, positions, uv, size, back_depth, recess):
    """Measure in the plane of the artwork so rotation cannot fake depth."""
    assert {positions[i] for i in cap} <= points
    normal = normals[cap[0]]
    assert all(normals[i] == normal for i in cap)
    origin = positions[cap[0]]

    def depth(point):
        return sum((a-b)*n for a, b, n in zip(point, origin, normal))

    assert all(abs(depth(positions[i])) < 1e-5 for i in cap)
    back, front = min(map(depth, points)), max(map(depth, points))
    assert -back > back_depth and front > recess
    for axis, span in enumerate(size):
        coords = [uv[i][axis] for i in cap]
        midpoints = []
        for edge in (min(coords), max(coords)):
            line = [positions[i] for i in cap if uv[i][axis] == edge]
            midpoints.append(tuple(sum(values)/len(values) for values in zip(*line)))
        assert abs(math.dist(*midpoints) - span) < 0.01
        if axis == 0:
            # Vertical slope along the artwork's horizontal centerline.
            roll = math.degrees(math.asin((midpoints[1][1] - midpoints[0][1]) / span))
    return normal, roll, front - back


def check_framing(tv, cart, title=frozenset(), motion=None):
    # On USA HOME, the battery outline reaches row 20 and the shadows
    # above the corner controls start at 216. Use continuous pixel edges.
    safe_top, safe_end = 21, 216
    focal = 120 / math.tan(math.radians(15))
    for eye in (-2, 0, 2):
        def project(point):
            x, y, z = point
            return (200 + focal * ((x-eye)/(44.786-z) + eye/44.786),
                    120 - focal * (y-1)/(44.786-z))

        xs, ys = zip(*map(project, tv | cart))
        assert min(xs) >= 0.06 * 400 and max(xs) <= 0.94 * 400
        assert safe_top + 5 <= min(ys) < max(ys) <= safe_end - 5
        assert abs((min(xs) + max(xs))/2 - 200) < 5
        if title:
            tx, ty = zip(*map(project, title))
            assert 24 <= min(tx) < max(tx) <= 376
            assert max(ys) < min(ty) < max(ty) <= safe_end - 1
            assert safe_end - 1 - max(ty) < 0.000006  # One projected float32 ULP.
            assert abs(max(ty) - min(ty) - 53.90589) < 0.00001
            assert [round(y, 5) for y in (min(ys), max(ys))] == [48.88264, 144.66644]
            print(f"  Eye {eye:+}: hardware x={min(xs):.5f}..{max(xs):.5f}, y={min(ys):.5f}..{max(ys):.5f}, "
                  f"title x={min(tx):.5f}..{max(tx):.5f}, y={min(ty):.6f}..{max(ty):.6f}")
            assert max(project(p)[0] for p in cart) < min(project(p)[0] for p in tv)
            if eye == 0:
                width = max(xs) - min(xs)
                original = max(tx) - min(tx)
                assert abs(original - 215.62330) < 0.0001
                assert abs(width - 196.26091) < 0.0001 and width < original
                assert abs((min(xs) + max(xs))/2 - 200) < 0.0001
                print(f"  Neutral group {width:.5f} px / title {original:.5f} px = {width/original:.8f}")
                # Vertical translation leaves projected X unchanged for every
                # eye. Projected Y is independent of eye offset. The monitor
                # belongs to the welded TV shell and inherits TV_00 motion.
                bounds = []
                for points, node in ((cart, "NES2"), (tv, "TV_00")):
                    projected = [(project(p)[1], focal / (44.786 - p[2])) for p in points]
                    for dy in motion[node]:
                        rows = [row - dy * scale for row, scale in projected]
                        bounds.append((min(rows), max(rows)))
                top, bottom = min(a for a, b in bounds), max(b for a, b in bounds)
                # Reserve room for the upward bounce during a spin while
                # keeping at least six pixels above the plaque at idle.
                assert safe_top + 22 <= top < bottom <= min(ty) - 6
                print(f"  Frames 0..600: y={top:.5f}..{bottom:.5f}, "
                      f"minimum plaque clearance {min(ty)-bottom:.5f} px")
        else:
            assert abs((min(ys) + max(ys))/2 - 120) < 5


def inspect_model(model):
    """Follow the CGFX relative pointers, independently of the encoder."""
    def ptr(offset):
        return offset + struct.unpack_from("<i", model, offset)[0]

    def buffer(offset):
        start = ptr(offset + 4)
        end = start + u32(model, offset)
        assert start % 16 == 0 and imag + 8 <= start < end <= len(model)
        return model[start:end]

    assert model[:4] == b"CGFX" and u32(model, 12) == len(model) <= 0x80000
    assert u32(model, 16) == 2 and model[20:24] == b"DATA"
    imag = 20 + u32(model, 24)
    assert model[imag:imag + 4] == b"IMAG" and imag + u32(model, imag + 4) == len(model)
    # Keep the recovery banner on the single opaque path. The experimental
    # second material passed desktop rendering but crashed HOME on hover.
    assert u32(model, 0x1C) == 1 and u32(model, 0x24) == 1
    assert b"COMMON2\0" not in model[:imag]
    cmdl = ptr(ptr(0x20) + 40)  # first DATA model dictionary entry
    assert model[cmdl + 4:cmdl + 8] == b"CMDL"
    assert model.startswith(b"COMMON\0", ptr(cmdl + 12))
    assert all(u32(model, cmdl + off) == 1 for off in (180, 188, 196))  # mesh, material, shape

    shape = ptr(ptr(cmdl + 200))
    assert model[shape + 4:shape + 8] == b"SOBJ"
    group = ptr(ptr(shape + 48))
    skeleton = ptr(cmdl + 224)
    bone_id = u32(model, ptr(group + 4))
    bone = ptr(ptr(skeleton + 28) + 40 + bone_id * 16)
    assert u32(model, bone + 212) == 0  # no billboard
    mesh = ptr(ptr(cmdl + 184))
    assert model[mesh + 36] and u32(model, mesh + 24) == u32(model, mesh + 28) == 0
    material = ptr(ptr(cmdl + 192) + 40)
    assert model[material + 4:material + 8] == b"MTOB"
    assert u32(model, material + 32) == 0  # opaque
    assert u32(model, material + 280) == 3  # depth test and write
    assert u32(model, material + 328) == 0x01010000
    assert u32(model, material + 360) == 1 and not any(model[material + 632:material + 644])
    mapper = ptr(material + 628)
    reference = ptr(mapper + 8)
    texture = ptr(ptr(0x28) + 40)
    assert ptr(reference + 28) == texture
    assert model[texture + 4:texture + 8] == b"TXOB"
    assert ptr(reference + 24) == ptr(texture + 12)
    assert model.startswith(b"atlas\0", ptr(texture + 12))
    assert struct.unpack_from("<II", model, texture + 24) == (128, 256)
    assert u32(model, texture + 52) == 4  # RGBA4
    image = ptr(texture + 56)
    assert struct.unpack_from("<II", model, image) == (128, 256)
    atlas = buffer(image + 8)
    assert len(atlas) == 256 * 128 * 2
    assert model[ptr(image + 12) + len(atlas):] == bytes(8)
    shader = ptr(material + 648)
    assert u32(model, shader + 48) == 0x00300030  # primary color, texture 0
    assert u32(model, shader + 60) == 0x00010001  # modulate RGB and alpha

    primitive = ptr(ptr(group + 16))
    assert u32(model, shape + 44) == u32(model, group + 12) == u32(model, primitive) == 1
    indices = ptr(ptr(primitive + 4))
    assert u32(model, indices) == 0x1403 and model[indices + 4:indices + 6] == b"\0\1"
    triangles = list(struct.iter_unpack("<3H", buffer(indices + 8)))
    streams = ptr(shape + 60)
    attributes = {}
    for i in range(u32(model, shape + 56)):
        stream = ptr(streams + i*4)
        assert u32(model, stream + 36) == 0x1406  # float
        count = u32(model, stream + 40)
        attributes[u32(model, stream + 4)] = list(struct.iter_unpack(
            f"<{count}f", buffer(stream + 20)))
    positions, normals, colors, uv = (attributes[i] for i in (0, 1, 3, 4))
    return check_hardware(positions, normals, colors, uv, triangles, atlas)


def check_hardware(positions, normals, colors, uv, triangles, atlas, title=None, motion=None):
    assert len(positions) == len(normals) == len(colors) == len(uv)
    # Both templates use the same two solids, including the welded screen.
    assert (len(positions), len(triangles)) == (1488, 720)
    assert set(i for tri in triangles for i in tri) == set(range(len(positions)))
    assert all(abs(math.hypot(*n) - 1) < 1e-5 for n in normals)
    assert len(set(colors)) > 100
    assert all(0 <= min(c) <= max(c) <= 1 and c[3] == 1 for c in colors)
    depths = {z for _, _, z in positions}
    # Uniform scale relative to the reference shells. Check widths in
    # projection independently, and depth and volume in model coordinates.
    uniform = 0.91 if title else 1
    scale = 0.882744632 * uniform if title else 1
    assert max(depths) - min(depths) > 10 * uniform and len(depths) > 100
    shells = check_solids(positions, normals, triangles, scale)

    check_framing(*shells, title or set(), motion)

    # The hardware samples the center of an opaque white texel in tile (28, 4).
    white = (224.5 / 256, 1 - 32.5 / 128)
    tile = (4 * 32 + 28) * 128
    assert atlas[tile:tile + 128] == b"\xff" * 128
    assert uv.count(white) > 0.98 * len(uv)
    assert all(len({uv[i] == white for i in tri}) == 1 for tri in triangles)
    texels = [(u*256, (1-v)*128) for u, v in uv]
    # The logo sits on its own flush quad on the upper left
    # plastic. It must read left to right and stay clear of the sticker.
    logo = {i for i, (x, y) in enumerate(texels) if 128 <= x < 233 and 64 <= y < 91}
    assert len(logo) == 4
    assert {positions[i] for i in logo} <= shells[1]
    assert all(not logo.intersection(t) or logo.issuperset(t) for t in triangles)
    corners = {texels[i]: positions[i] for i in logo}
    for y in (64.5, 90.5):
        assert corners[128.5, y][0] < corners[232.5, y][0]
    for x in (128.5, 232.5):
        assert corners[x, 64.5][1] > corners[x, 90.5][1]
    artwork = logo.copy()
    for points, left, top, width, height, size, back_depth, recess in (
            (shells[0], 0, 0, 128, 128, (9.3, 9.3), 7.5, 0.52),
            (shells[1], 128, 0, 64, 64, (5.1, 5.1), 0.94, 0.08)):
        cap = [i for i, (x, y) in enumerate(texels)
               if left <= x < left+width and top <= y < top+height]
        artwork.update(cap)
        normal, roll, thickness = check_subject(
            points, cap, normals, positions, uv,
            tuple(s * scale for s in size), back_depth * scale, recess * scale)
        if points is shells[0]:
            nx, ny, nz = normal
            assert 5 <= math.degrees(math.asin(-ny)) <= 8
            assert -36 <= math.degrees(math.atan2(nx, nz)) <= -28
            assert abs(roll) < 1
        else:
            assert min(p[1] for p in corners.values()) > max(positions[i][1] for i in cap)
            # Project along the print baseline to remove perspective and
            # yaw. Its left edge should align with the label to within 0.2.
            right = tuple(b-a for a, b in zip(corners[128.5, 64.5], corners[232.5, 64.5]))

            def along(point, axis):
                return sum(a*b for a, b in zip(point, axis)) / math.hypot(*axis)

            offset = min(along(p, right) for p in corners.values()) - min(
                along(positions[i], right) for i in cap)
            assert -0.2 * scale < offset <= 0
            front = max(along(p, normal) for p in points)
            assert all(abs(along(p, normal) - front) < 1e-5 for p in corners.values())
            # Project onto the label normal to measure the full shell, including
            # its recessed sticker. The original local depth was 2.80 units.
            assert abs(thickness / (0.75 * scale) - 1.40) < 1e-5
        xs, ys = zip(*(texels[i] for i in cap))
        assert (min(xs), max(xs)) == (left+0.5, left+width-0.5)
        assert (min(ys), max(ys)) == (top+0.5, top+height-0.5)
    assert artwork == {i for i, coord in enumerate(uv) if coord != white}
    return len(positions), len(triangles), len(shells), atlas


def inspect_locale(locale):
    # Original slot 10, including its one-entry texture dictionary and IMAG.
    assert hashlib.sha256(locale[:384]).hexdigest() == (
        "47ddd265583674a0310e64c7b623156bb2e415663dcafd145382341c5f45cfd6")
    assert len(locale) == u32(locale, 12) == 384 + 32768
    assert u32(locale, 28) == 0 and u32(locale, 36) == 1
    texture = 192
    assert struct.unpack_from("<8I", locale, texture + 24) == (64, 256, 0x6758, 0x1401, 1, 0, 0, 5)
    image = texture + 56 + u32(locale, texture + 56)
    assert u32(locale, image + 20) == 16
    assert image + 12 + u32(locale, image + 12) == 384
    pixels = locale[384:]
    source = (Path(__file__).resolve().parents[1] / "aux/cia/common2.la8").read_bytes()
    assert pixels[::2] == source[::2]
    changed_rows = set()
    for i, (before, after) in enumerate(zip(source[1::2], pixels[1::2])):
        if before == after:
            continue
        tile, morton = divmod(i, 64)
        x = tile % 32 * 8 + sum((morton >> (2*k) & 1) << k for k in range(3))
        y = tile // 32 * 8 + sum((morton >> (2*k+1) & 1) << k for k in range(3))
        assert 98 <= x < 246 and 6 <= y < 52
        changed_rows.add(y)
    assert min(changed_rows) < 33 and max(changed_rows) > 36
    return pixels


def check_animation(model, cmdl, ptr, entry, named):
    """Decode the live COMMON transform tracks and sample the loop seam too."""
    def dictionary(table, names):
        assert u32(model, table - 4) == len(names)
        start = ptr(table)
        assert struct.unpack_from("<4sII", model, start) == (b"DICT", 28+16*len(names), len(names))
        for i, name in enumerate(names):
            named(start + 36 + 16*i, name)

    dictionary(104, ("COMMON",))
    assert not any(model[108:148])  # no other animations or emitters
    animation = entry(104, 0)
    assert animation == 0x4a5c
    assert struct.unpack_from("<4sI", model, animation) == (b"CANM", 0x05000000)
    named(animation + 8, "COMMON")
    named(animation + 12, "SkeletalAnimation")
    assert struct.unpack_from("<If", model, animation + 16) == (1, 600)
    group = entry(cmdl + 44, 0)
    named(group + 8, "SkeletalAnimation")
    dictionary(group + 20, ("Nw4cRoot", "RootM", "NES2", "TV_00", "monitor_00", "title"))
    members = animation + 28
    tracks = ("RootM", "NES2", "TV_00")
    dictionary(members, tracks)
    motion = {}
    for i, name in enumerate(tracks):
        member = entry(members, i)
        named(member + 4, name)
        named(member + 8, name)
        assert u32(model, member + 16) == 5  # Transform
        flags = u32(model, member)
        if name == "RootM":
            # The registered yaw must counter HOME's idle orbit at every
            # frame. Check both values and tangents of the Hermite128 keys.
            assert member == 0x4ad0 and flags == 0x03ef0000
            curve = ptr(member + 36)
            assert struct.unpack_from("<ffIII", model, curve) == (0, 600, 0, 4, 1)
            segment = ptr(curve + 20)
            assert struct.unpack_from("<ffII", model, segment) == (0, 600, 8, 2)
            for j in range(2):
                frame, yaw, left, right = struct.unpack_from("<4f", model, segment + 20 + 16*j)
                assert frame == 600*j and abs(yaw - math.tau*j) < 2e-7
                assert all(abs(slope - math.tau/600) < 2e-9 for slope in (left, right))
            continue
        assert flags == 0x02ff0000  # only PosY is live
        curve = ptr(member + 52)
        assert struct.unpack_from("<ffIII", model, curve) == (0, 600, 0, 4, 1)
        segment = ptr(curve + 20)
        # Cubic spline, UnifiedHermite96, five frame/value/slope triples.
        assert struct.unpack_from("<ffII", model, segment) == (0, 600, 0x68, 5)
        keys = [struct.unpack_from("<3f", model, segment + 20 + 12*j) for j in range(5)]
        baseline, excursion = (-1.10, 0.3) if name == "NES2" else (-0.5, -0.48016)
        for j, (frame, value, slope) in enumerate(keys):
            assert frame == 150*j and slope == 0
            assert abs(value - (baseline + (j % 2)*excursion)) < 1e-7
        # With zero tangents, Hermite interpolation is monotone on each
        # span, so these samples include the exact continuous extrema.
        samples = []
        for (a, start, _), (b, end, _) in zip(keys, keys[1:]):
            for frame in range(int(a), int(b)):
                t = (frame - a) / (b - a)
                samples.append(start + (end - start) * t*t*(3 - 2*t))
        samples.append(keys[-1][1])
        assert len(samples) == 601 and samples[0] == samples[-1]
        motion[name] = samples
        print(f"  {name} Y={min(samples):.8f}..{max(samples):.8f}, 600-frame loop, RootM yaw 0..2π")
    return motion


def inspect_candidate(model):
    """Compare to the source VC DATA structures and follow every live buffer."""
    def ptr(offset):
        return offset + struct.unpack_from("<i", model, offset)[0]

    def entry(table, index):
        return ptr(ptr(table) + 40 + 16*index)

    def named(offset, name):
        assert model.startswith(name.encode() + b"\0", ptr(offset))

    spans = []

    def buffer(offset):
        start = ptr(offset + 4)
        end = start + u32(model, offset)
        assert start % 128 == 0 and imag + 8 <= start < end <= len(model)
        assert all(end <= a or start >= b for a, b in spans)
        spans.append((start, end))
        return model[start:end]

    assert model[:4] == b"CGFX" and u32(model, 12) == len(model) <= 0x80000
    assert model[20:24] == b"DATA" and u32(model, 16) == 2
    imag = 20 + u32(model, 24)
    assert model[imag:imag+4] == b"IMAG" and imag + u32(model, imag + 4) == len(model)
    assert (u32(model, 28), u32(model, 36), u32(model, 100)) == (1, 5, 1)
    cmdl = entry(32, 0)
    named(cmdl + 12, "COMMON")
    assert all(u32(model, cmdl + off) == 4 for off in (180, 188, 196))
    bones = ptr(cmdl + 224) + 28
    assert u32(model, bones - 4) == 6
    motion = check_animation(model, cmdl, ptr, entry, named)
    # Pin the entire HOME-tested prefix including dictionary trees,
    # bind-pose mesh positions, plaque placement and active spline data.
    assert hashlib.sha256(model[:-65536]).hexdigest() == (
        "ae53c7c371978c8cb8a74857eba9ef51ff0f4c2c2699aa544906477179fff1d3")
    identity = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
    for i, (node, parent) in enumerate((("Nw4cRoot", -1), ("RootM", 0), ("NES2", 1),
                                        ("TV_00", 1), ("monitor_00", 3), ("title", 0))):
        bone = entry(bones, i)
        named(bone, node)
        assert struct.unpack_from("<Ii", model, bone+8) == (i, parent)
        if parent >= 0:
            assert ptr(bone+16) == entry(bones, parent)
        else:
            assert u32(model, bone+16) == 0
        assert struct.unpack_from("<9f", model, bone+32) == (1, 1, 1, 0, 0, 0, 0, 0, 0)
        assert struct.unpack_from("<36f", model, bone+68) == identity * 3
        # Only the title stays facing the viewer during a spin.
        assert u32(model, bone+212) == (6 if node == "title" else 0)

    # Source byte spans from Galaga slot 0. These cover the full title mesh,
    # MTOB including mapper, sampler and shader, and the entire title bone.
    mesh = ptr(ptr(cmdl + 184) + 12)
    material = entry(cmdl + 192, 1)
    bone = entry(bones, 5)
    for offset, length, digest in (
        (mesh, 128, "10d551bf418761af382f1c14eccf9c7cc18557dab26ef769380e8b5e6dffc3bc"),
        (material, 1168, "2992ef3715f2b23eb5e780fd529bdd5c6dd0f33ba438f97d4b8c2f47f21b74fa"),
        (bone, 224, "897c6622655867592037aabfc339ebde0fd83bdd43a08db8e6bdb7e121a9b1ad"),
        (cmdl, 0x1a00-0x1dc, "a676046470271ee5ea3431cd732b85705c922e8a5575c5a29985f47937498345"),
    ):
        assert hashlib.sha256(model[offset:offset+length]).hexdigest() == digest
    named(bone, "title")
    assert u32(model, bone + 8) == 5 and u32(model, bone + 212) == 6
    assert model[mesh + 37] == 2
    named(material + 12, "COMMON2")
    assert [u32(model, material + off) for off in (8, 24, 32, 280, 328, 720)] == [
        0x06000100, 1, 1, 1, 0x76760000, 0x09e5c47e]
    mapper = ptr(material + 628)
    assert u32(model, mapper + 36) == 0x2206 and u32(model, ptr(mapper + 12) + 8) == 1
    shader = ptr(material + 648)
    assert u32(model, shader + 48) == 0x0e300e33 and u32(model, shader + 60) == 0x00010000
    plastic = entry(cmdl + 192, 3)
    assert [u32(model, plastic + off) for off in (24, 32, 280, 328, 720)] == [
        0, 0, 3, 0x01010000, 0x75d75ade]
    shader = ptr(plastic + 648)
    assert u32(model, shader + 48) == 0x00300030 and u32(model, shader + 60) == 0x00010001
    for mat, name in ((material, "COMMON2"), (plastic, "COMMON5")):
        reference = ptr(ptr(mat + 628) + 8)
        named(reference + 24, name)
        assert u32(model, reference + 28) == 0
    for index, name in enumerate(("COMMON1", "COMMON2", "COMMON3", "COMMON5", "COMMON6")):
        texture = entry(40, index)
        named(texture + 12, name)
        named(ptr(40) + 36 + index*16, name)
        image = ptr(texture + 56)
        data = buffer(image + 8)
        assert model[image:image+8] == model[texture+24:texture+32]
        assert u32(model, texture + 40) == 1
        if name == "COMMON5":
            assert struct.unpack_from("<II", model, image) == (128, 256)
            assert u32(model, texture + 52) == 4 and len(data) == 65536
            atlas = data
        else:
            assert struct.unpack_from("<8I", model, texture + 24) == (
                8, 8, 0x6757, 0x6761, 1, 0, 0, 10)
            assert u32(model, image + 20) == 4 and data == b"\xff" * 32

    attributes = defaultdict(list)
    triangles = []
    for index, node in enumerate(("NES2", "TV_00", "monitor_00", "title")):
        mesh = ptr(ptr(cmdl + 184) + index*4)
        named(mesh + 112, node)
        assert ptr(mesh + 32) == cmdl and model[mesh + 36] == 1
        assert struct.unpack_from("<II", model, mesh + 24) == (index, 1 if index == 3 else 3)
        shape = ptr(ptr(cmdl + 200) + index*4)
        group = ptr(ptr(shape + 48))
        primitive = ptr(ptr(group + 16))
        assert u32(model, shape + 44) == u32(model, group + 12) == u32(model, primitive) == 1
        assert u32(model, group) == 1 and u32(model, ptr(group + 4)) == index + 2
        indices = ptr(ptr(primitive + 4))
        streams = ptr(shape + 60)
        if index == 3:
            box = ptr(shape + 28)
            assert math.dist(struct.unpack_from("<3f", model, box + 52), (17.7113, 4.42781, 0)) < 1e-5
            assert u32(model, indices) == 0x1401 and buffer(indices + 8) == bytes((0, 1, 2, 1, 3, 2))
            assert u32(model, shape + 56) == 2
            stream, normal = ptr(streams), ptr(streams + 4)
            assert u32(model, stream) == 0x40000002
            assert struct.unpack_from("<II", model, stream + 36) == (20, 2)
            for j, (usage, count, offset) in enumerate(((0, 3, 0), (4, 2, 12))):
                attribute = ptr(ptr(stream + 44) + j*4)
                assert u32(model, attribute + 4) == usage
                assert struct.unpack_from("<IIfI", model, attribute + 36) == (0x1406, count, 1, offset)
            assert struct.unpack_from("<5I", model, normal) == (0x80000000, 1, 1, 0x1406, 3)
            assert struct.unpack_from("<3f", model, ptr(normal + 28)) == (0, 0, 1)
            vertices = list(struct.iter_unpack("<5f", buffer(stream + 20)))
            assert len(vertices) == 4
            title = {v[:3] for v in vertices}
            center = tuple((min(axis) + max(axis)) / 2 for axis in zip(*title))
            assert math.dist(struct.unpack_from("<3f", model, box + 4), center) < 1e-6
            continue

        assert u32(model, indices) == 0x1403 and u32(model, shape + 56) == 4
        base = len(attributes[0])
        for j, (usage, count) in enumerate(((0, 3), (1, 3), (3, 4), (4, 2))):
            stream = ptr(streams + 4*j)
            assert u32(model, stream) == 0x40000001 and u32(model, stream + 4) == usage
            assert struct.unpack_from("<IIfI", model, stream + 36) == (0x1406, count, 1, 0)
            attributes[usage].extend(struct.iter_unpack(f"<{count}f", buffer(stream + 20)))
            assert len(attributes[usage]) == len(attributes[0])
        box = ptr(shape + 28)
        axes = list(zip(*attributes[0][base:]))
        center = [(min(axis) + max(axis))/2 for axis in axes]
        span = [max(axis) - min(axis) for axis in axes]
        assert math.dist(struct.unpack_from("<3f", model, box + 4), center) < 2e-6
        assert math.dist(struct.unpack_from("<3f", model, box + 52), span) < 2e-6
        for tri in struct.iter_unpack("<3H", buffer(indices + 8)):
            assert base + max(tri) < len(attributes[0])
            triangles.append(tuple(base + i for i in tri))
    assert len(spans) == 22 and max(end for _, end in spans) == len(model)
    return check_hardware(*(attributes[i] for i in (0, 1, 3, 4)), triangles, atlas, title, motion)


def review_previews(directory, name, slots):
    from PIL import Image

    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "aux/cia"))
    import banner
    for eye, suffix in ((0, ""), (-1, "-left"), (1, "-right")):
        def render(size):
            return banner.preview(slots[0], eye, size=size, localized=slots.get(10))

        with Image.open(directory / f"{name}-banner{suffix}.png") as png:
            assert png.tobytes() == render((256, 128)).tobytes()
        render((400, 240)).save(directory / f"{name}-home{suffix}.png")
        render((800, 480)).save(directory / f"{name}-home{suffix}-2x.png")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--previews", action="store_true")
    args = parser.parse_args()
    directory = args.directory
    stereo = None
    for name in ("game", "runtime"):
        cia = (directory / f"p8vc-{name}.cia").read_bytes()
        check_icon(cia, directory / f"{name}-icon.png")
        slots, cwav = extract_banner(cia)
        model = slots[0]
        assert model == (directory / f"{name}-banner.cgfx").read_bytes()
        if stereo is None:
            stereo = check_capture(directory)
        check_hover(cwav, stereo)
        if (directory / f"{name}-banner-ue.cgfx").exists():
            assert set(slots) == {0, 10}
            assert slots[10] == (directory / f"{name}-banner-ue.cgfx").read_bytes()
            inspect_locale(slots[10])
            result = inspect_candidate(model)
        else:
            assert set(slots) == {0}
            result = inspect_model(model)
        if args.previews:
            review_previews(directory, name, slots)
        vertices, triangles, shells, _ = result
        print(name, len(model), "bytes,", vertices, "hardware vertices,", triangles,
              "hardware triangles,", shells, "closed shells, CBMD slots", sorted(slots))
