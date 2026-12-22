"""HOME Menu metadata runs on the host. Pillow enables PNG checks as well."""
from importlib.util import find_spec
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from cia_banner import inspect_candidate, inspect_locale, inspect_model

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "aux" / "cia"))
import presentation as home
from pico_cart import read_cart_from_source
from pico_defs import mem_sprite_addr


def label_rows():
    return ("8" * 64 + "v" * 64 + "\n") * 128


def make_raw_screen(path, palette0=None, screen_byte=0):
    raw = bytearray(8192 + 16)
    raw[:8192] = bytes([screen_byte]) * 8192
    if palette0 is not None:
        raw[8192] = palette0
    Path(path).write_bytes(raw)
    return path


class Metadata(unittest.TestCase):
    def test_profiles_and_title_priority(self):
        cart = read_cart_from_source("__lua__\n-- first\n-- by author\n")
        game = home.Presentation.from_cart(cart)
        self.assertEqual(game, home.Presentation("P8VC Game", "P8VC Game", "P8VC", "first"))
        cart.set_raw_title(["metadata", "author"])
        self.assertEqual(home.Presentation.from_cart(cart).display_title, "metadata")
        self.assertEqual(home.Presentation.from_cart(cart, title="Custom").display_title, "Custom")
        self.assertEqual(home.Presentation.from_cart(cart, title="Custom", display_title="Art"),
                         home.Presentation("Custom", "Custom", "P8VC", "Art"))
        empty = read_cart_from_source("__lua__\nprint(1)\n")
        runtime = home.Presentation.from_cart(empty, "runtime")
        self.assertEqual(runtime, home.Presentation("P8VC Starfall", "P8VC Starfall",
                                                    "P8VC", "P8VC Starfall"))

    def test_smdh_limits(self):
        cart = read_cart_from_source("__lua__\n")
        name = "a" * 62 + "🚀" + "b" * 100
        title = home.Presentation.from_cart(cart, title=name, publisher="🚀" * 32)
        self.assertEqual(title.short_title, "a" * 62)
        self.assertEqual(title.long_title, name[:126])
        self.assertEqual(title.publisher, "🚀" * 31)
        title = home.Presentation.from_cart(cart, title=" A\n B\x00C  ", publisher="\t")
        self.assertEqual((title.short_title, title.publisher), ("A B C", "P8VC"))

    def test_unicode_display_title_and_publisher_cleaning(self):
        cart = read_cart_from_source("__lua__\n-- Cafe\n-- by author\n")
        game = home.Presentation.from_cart(cart, display_title="Café 🎲")
        self.assertEqual(game.display_title, "Café 🎲")
        self.assertEqual(game.short_title, "P8VC Game")
        self.assertEqual(game.publisher, "P8VC")
        custom = home.Presentation.from_cart(cart, profile="runtime",
                                             publisher="  Pub\tCo  ")
        self.assertEqual(custom.short_title, "P8VC Starfall")
        self.assertEqual(custom.display_title, "Cafe")
        self.assertEqual(custom.publisher, "Pub Co")


@unittest.skipUnless(find_spec("PIL"), "run with devkitpro Python for image checks")
class Artwork(unittest.TestCase):
    def test_raw_screen_decoding(self):
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            raw = bytearray(8192 + 16)
            raw[:8192] = bytes([0x10]) * 8192  # even x = index 0, odd x = index 1
            raw[8192] = 0x80 | 0x0B  # palette entry 0 -> color 27 (high bit set)
            raw[8193] = 0x02         # palette entry 1 -> color 2
            path = directory / "screen.raw"
            path.write_bytes(raw)
            image = home.screen_image(path)
            self.assertEqual((image.mode, image.size), ("RGB", (128, 128)))
            self.assertEqual(image.getpixel((0, 0)), home.PALETTE[27])
            self.assertEqual(image.getpixel((1, 0)), home.PALETTE[2])
            self.assertEqual(image.getpixel((127, 127)), home.PALETTE[2])
            self.assertNotEqual(home.PALETTE[27], home.PALETTE[11])
            self.assertIsNone(home.screen_image(None))
            self.assertIsNone(home.screen_image(""))
            empty = directory / "empty.raw"
            empty.write_bytes(b"")
            self.assertIsNone(home.screen_image(empty))
            short = directory / "short.raw"
            short.write_bytes(b"\0" * 8192)
            self.assertIsNone(home.screen_image(short))
            self.assertIsNone(home.screen_image(directory / "missing.raw"))

    def test_source_rules(self):
        from PIL import Image

        fallback_cart = read_cart_from_source("__lua__\nprint(1)\n")
        self.assertIsNone(home.cart_label_art(fallback_cart))
        standby = home.standby_screen()
        self.assertEqual((standby.mode, standby.size), ("RGB", (128, 128)))
        self.assertEqual(standby.getpixel((0, 0)), (16, 24, 52))
        self.assertEqual(standby.getpixel((64, 52)), home.P8[7])
        self.assertEqual(home.crt_screen(fallback_cart).tobytes(), standby.tobytes())

        # __label__ art wins even for a cart named Starfall.
        labeled_cart = read_cart_from_source(
            "__lua__\n-- Starfall\n__label__\n" + label_rows())
        label_art = home.cart_label_art(labeled_cart)
        self.assertEqual((label_art.mode, label_art.size), ("RGB", (128, 128)))
        self.assertEqual(label_art.getpixel((0, 0)), home.PALETTE[8])
        self.assertEqual(label_art.getpixel((64, 0)), home.PALETTE[31])
        self.assertEqual(label_art.getpixel((127, 127)), home.PALETTE[31])
        self.assertEqual(home.crt_screen(labeled_cart).tobytes(), label_art.tobytes())

        # Starfall emblem uses the passed cart's sprites and requires both.
        starfall_cart = read_cart_from_source("__lua__\n-- StarFall\nprint(1)\n")
        self.assertIsNone(home.cart_label_art(starfall_cart))
        for sprite, color in [(1, 8), (2, 9)]:
            for y in range(8):
                for x in range(8):
                    starfall_cart.rom.set4(mem_sprite_addr(sprite * 8 + x, y), color)
        emblem = home.cart_label_art(starfall_cart)
        self.assertEqual((emblem.mode, emblem.size), ("RGB", (128, 128)))
        self.assertEqual(emblem.getpixel((0, 0)), (16, 24, 52))
        self.assertEqual(emblem.getpixel((16, 32)), home.PALETTE[8])
        self.assertEqual(emblem.getpixel((68, 84)), home.PALETTE[9])
        real_cart = read_cart_from_source((ROOT / "carts" / "starfall.p8").read_text())
        real_emblem = home.cart_label_art(real_cart)
        self.assertIsNotNone(real_emblem)
        self.assertNotEqual(real_emblem.tobytes(), emblem.tobytes())
        one_sprite = read_cart_from_source("__lua__\n-- Starfall\n")
        for y in range(8):
            for x in range(8):
                one_sprite.rom.set4(mem_sprite_addr(8 + x, y), 8)
        self.assertIsNone(home.cart_label_art(one_sprite))

        # A valid capture always takes priority over label/standby for the CRT.
        capture = Image.new("RGB", (128, 128), home.PALETTE[27])
        self.assertIs(home.crt_screen(labeled_cart, capture), capture)
        self.assertIs(home.crt_screen(fallback_cart, capture), capture)

        # Public render returns (icon, banner) RGB images; presentation is accepted.
        icon, banner = home.render(labeled_cart, home.Presentation.from_cart(labeled_cart))
        self.assertEqual((icon.mode, icon.size), ("RGB", (48, 48)))
        self.assertEqual((banner.mode, banner.size), ("RGB", (256, 128)))

    def test_official_vc_icon_frame(self):
        from PIL import Image

        frame_path = ROOT / "aux" / "cia" / "vc-icon-frame.png"
        with Image.open(frame_path) as source:
            frame = source.convert("RGBA")
        self.assertEqual(frame.size, (48, 48))
        red = Image.new("RGB", (128, 128), home.PALETTE[8])
        blue = Image.new("RGB", (128, 128), home.PALETTE[12])
        red_icon = home.render_final_icon(red)
        blue_icon = home.render_final_icon(blue)
        for y in range(48):
            for x in range(48):
                border = x < 4 or x >= 44 or y < 4 or y >= 44
                self.assertEqual(frame.getpixel((x, y))[3], 255 if border else 0)
                if border:
                    expected = frame.getpixel((x, y))[:3]
                    self.assertEqual(red_icon.getpixel((x, y)), expected)
                    self.assertEqual(blue_icon.getpixel((x, y)), expected)
        self.assertEqual(red_icon.crop((4, 4, 44, 44)),
                         home.crisp_pixel_downsample(red, (40, 40)))
        self.assertEqual(blue_icon.crop((4, 4, 44, 44)),
                         home.crisp_pixel_downsample(blue, (40, 40)))

    def test_generate_starfall_and_determinism(self):
        from PIL import Image

        with tempfile.TemporaryDirectory() as directory:
            prefix = Path(directory) / "space here" / "game"
            title = 'A "quoted" $title & café'
            cart = ROOT / "carts" / "starfall.p8"
            presentation = home.generate(cart, prefix, profile="runtime", title=title)
            self.assertEqual(presentation.short_title, title)
            files = sorted(prefix.parent.iterdir())
            self.assertEqual([p.name for p in files],
                             ["game-banner-left.png", "game-banner-right.png",
                              "game-banner-ue.cgfx", "game-banner.cgfx",
                              "game-banner.png", "game-icon.png", "game-title.json"])
            metadata = json.loads(files[-1].read_text(encoding="utf-8"))
            self.assertEqual(metadata, {
                "short_title": title,
                "long_title": title,
                "publisher": "P8VC",
                "display_title": title,
            })
            self.assertNotEqual(files[0].read_bytes(), files[1].read_bytes())
            plaque, model = files[2].read_bytes(), files[3].read_bytes()
            self.assertEqual(plaque, home.scene.localized_title(title))
            inspect_candidate(model)
            for eye, file in ((-1, files[0]), (0, files[4]), (1, files[1])):
                with Image.open(file) as review:
                    expected = home.scene.preview(model, eye, localized=plaque)
                    self.assertEqual(review.tobytes(), expected.tobytes())
            for file, size in [(files[0], (256, 128)), (files[1], (256, 128)),
                               (files[4], (256, 128)), (files[5], (48, 48))]:
                with Image.open(file) as image:
                    self.assertEqual((image.format, image.mode, image.size),
                                     ("PNG", "RGB", size))
                    image.load()
            original = [file.read_bytes() for file in files]
            home.generate(cart, prefix, profile="runtime", title=title)
            self.assertEqual(original, [file.read_bytes() for file in files])
            # The author reaches the plaque without touching the hardware model.
            home.generate(cart, prefix, profile="runtime", title=title, publisher="Zep")
            self.assertEqual(files[2].read_bytes(), home.scene.localized_title(title, "Zep"))
            self.assertNotEqual(files[2].read_bytes(), plaque)
            self.assertEqual(files[3].read_bytes(), model)
            # A new title changes the plaque and metadata, not the hardware model.
            home.generate(cart, prefix, profile="runtime", title="Different title")
            self.assertEqual(files[3].read_bytes(), model)
            self.assertNotEqual(files[2].read_bytes(), plaque)
            self.assertNotEqual(files[-1].read_bytes(), original[-1])

    def test_volumetric_banner_and_artwork(self):
        from PIL import Image

        screen = Image.new("RGB", (128, 128))
        screen.putdata([(x*2, y*2, 96) for y in range(128) for x in range(128)])
        label = Image.new("RGB", (64, 64))
        label.putdata([(32, x*4, y*4) for y in range(64) for x in range(64)])
        original = screen.copy(), label.copy()
        model = home.scene.encode(screen, label)
        _, _, _, atlas = inspect_model(model)
        candidate = home.scene.encode(screen, label, vc_candidate=True)
        self.assertEqual(inspect_candidate(candidate)[-1], atlas)
        self.assertEqual((screen, label), original)
        # Five 30-bit rows from the reference PNG, read left to right.
        logo = (0x1ef39e0f, 0x36663609, 0x3e6636df, 0x30663619, 0x30f7bc1f)
        # The sparkle sits four pixels higher. Each nibble is one RGBA4
        # channel from the reference, with white in the center.
        sparkle = (
            (0x556, 0x556, 0xf04, 0x556, 0x556),
            (0x556, 0xf90, 0xfff, 0xfcb, 0x556),
            (0xfe2, 0xfff, 0xfff, 0xfff, 0xf7a),
            (0x556, 0x0e3, 0xfff, 0x87a, 0x556),
            (0x556, 0x556, 0x2af, 0x556, 0x556),
        )
        # Independently decode Morton tiles, including the blank area sampled
        # by the vertex-colored hardware. No painted hardware in the atlas.
        for y in range(128):
            for x in range(256):
                tile = (y // 8 * 32 + x // 8) * 64
                morton = sum((((x >> k) & 1) + 2 * ((y >> k) & 1)) << (2 * k)
                             for k in range(3))
                color, = struct.unpack_from("<H", atlas, 2 * (tile + morton))
                expected = (255, 255, 255)
                if x < 128 and y < 128:
                    expected = screen.getpixel((x, y))
                elif 128 <= x < 233 and 64 <= y < 91:
                    # Check the entire print separately from the two images.
                    u, v = (x - 128) // 3, (y - 64) // 3
                    ink = 0x556
                    if u >= 30 and v < 5:
                        ink = sparkle[v][u - 30]
                    elif u < 30 and v >= 4 and logo[v - 4] & (1 << (29 - u)):
                        ink = 0xfff
                    self.assertEqual(color, (ink << 4) | 15)
                    continue
                elif x < 192 and y < 64:
                    expected = label.getpixel((x - 128, y))
                self.assertEqual(color & 15, 15)
                self.assertEqual(tuple((color >> bit) & 15 for bit in (12, 8, 4)),
                                 tuple(c >> 4 for c in expected))

    def test_plaque_source_and_text(self):
        from PIL import Image, ImageChops

        source = (ROOT / "aux/cia/common2.la8").read_bytes()
        self.assertEqual(hashlib.sha256(source).hexdigest(),
                         "210f0d57088c3285060d92d7dbc753931fbc0768118969b0a1e6a1d2fa18ca1b")

        def decode(data):
            # Decode independently of the preview, including transparent texels.
            result = Image.new("L", (256, 64))
            for y in range(64):
                for x in range(256):
                    tile = (y // 8 * 32 + x // 8) * 64
                    morton = sum((((x >> k) & 1) + 2 * ((y >> k) & 1)) << (2 * k)
                                 for k in range(3))
                    result.putpixel((x, y), data[2 * (tile + morton) + 1])
            return result

        original = decode(source)
        # Reconstruct the entire clean field from the opposite margin.
        background = original.copy()
        for y in range(6, 58):
            background.paste(original.getpixel((245, y)), (94, y, 246, y + 1))
        self.assertEqual(ImageChops.difference(original, background).getbbox(), (107, 17, 238, 47))

        def plaque(text, author=""):
            data = inspect_locale(home.scene.localized_title(text, author))
            self.assertEqual(data[::2], source[::2])
            face = decode(data)
            self.assertEqual(home.scene._plaque_image(data).getchannel("L").tobytes(),
                             face.tobytes())
            return face

        blank = plaque("")
        # All Galaga lettering is gone. Only the centered platform line remains.
        platform = ImageChops.difference(blank, background).getbbox()
        left, top, right, bottom = platform
        self.assertTrue(140 < left < right < 204 and 35 < top < bottom < 52)
        self.assertAlmostEqual((left + right) / 2, 172, delta=1)

        # The author replaces the platform and stays on its own line.
        bare = background.tobytes()
        self.assertEqual(plaque("", "PICO-8").tobytes(), blank.tobytes())
        lines = {}
        for author in ("Maddy Thorson & Noel Berry", "zep", "jpqgy ÅÉ", "W" * 63, "W" * 60):
            face = plaque("", author)
            self.assertNotIn(face.tobytes(), (blank.tobytes(), bare))
            left, top, right, bottom = ImageChops.difference(face, background).getbbox()
            self.assertTrue(98 <= left < right <= 246 and 33 < top < bottom < 54, author)
            self.assertAlmostEqual((left + right) / 2, 172, delta=2)
            lines[author] = right - left
        self.assertEqual(plaque("", "W" * 63).tobytes(), plaque("", "W" * 60).tobytes())
        self.assertNotEqual(plaque("", "Maddy Thorson & Noel Berry").tobytes(),
                            plaque("", "Maddy Thorson & Noel Berr").tobytes())
        self.assertLess(lines["zep"], lines["Maddy Thorson & Noel Berry"])

        def ink_bounds(text):
            left, top, right, bottom = ImageChops.difference(plaque(text), blank).getbbox()
            self.assertTrue(98 <= left < right <= 246 and 6 <= top < bottom <= 36)
            self.assertAlmostEqual((left + right) / 2, 172, delta=2)
            return bottom - top

        self.assertGreater(ink_bounds("Café Racer"), ink_bounds("W" * 63))
        self.assertGreater(ink_bounds("The Adventures of Starfall"), 20)
        self.assertEqual(plaque("W" * 63).tobytes(), plaque("W" * 120).tobytes())

    def test_candidate_preview(self):
        from PIL import Image, ImageChops

        art = home.standby_screen()
        model = home.scene.encode(art, art, vc_candidate=True)
        locales = [home.scene.localized_title(text) for text in ("Starfall", "Café Racer")]
        transparent = locales[0][:384] + bytes(256 * 64 * 2)
        for eye in (-1, 0, 1):
            a, b = (home.scene.preview(model, eye, localized=locale) for locale in locales)
            # The 128-row preview fits the 240-row HOME scene. Include
            # the resampling fringe when checking the entire plaque.
            background = home.scene.preview(model, eye, localized=transparent)
            bounds = ImageChops.difference(a, background).getbbox()
            self.assertEqual(bounds[1::2], (84, 117))
            left, top, right, bottom = ImageChops.difference(a, b).getbbox()
            self.assertTrue(110 < left < right < 186 and 87 < top < bottom < 106)

        def sample(alpha):
            # Replace only the packaged slot 10 pixels, retaining the CGFX header.
            locale = locales[0][:384] + bytes((alpha, 255)) * (256 * 64)
            return home.scene.preview(model, localized=locale).getpixel((110, 100))

        sky = sample(0)
        self.assertLess(max(sky), 50)
        for bg, blended in zip(sky, sample(128)):
            self.assertAlmostEqual(blended, bg + (255 - bg) * 128 / 255, delta=1)

        with tempfile.TemporaryDirectory() as directory:
            prefix = Path(directory) / "game"
            home.generate(ROOT / "carts/starfall.p8", prefix, vc_candidate=True,
                          title="Metadata", display_title="Café Racer")
            model = Path(f"{prefix}-banner.cgfx").read_bytes()
            self.assertEqual(Path(f"{prefix}-banner-ue.cgfx").read_bytes(), locales[1])
            for suffix, eye in (("", 0), ("-left", -1), ("-right", 1)):
                with Image.open(f"{prefix}-banner{suffix}.png") as preview:
                    expected = home.scene.preview(model, eye, localized=locales[1])
                    self.assertEqual(preview.tobytes(), expected.tobytes())

    def test_labeled_generate_uses_capture(self):
        from PIL import Image

        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            cart_path = directory / "labeled.p8"
            cart_path.write_text(
                "pico-8 cartridge // http://www.pico-8.com\nversion 42\n__lua__\n"
                "-- Sunset Drift\nprint(1)\n__label__\n" + label_rows(),
                encoding="utf-8")
            raw = make_raw_screen(directory / "screen.raw", palette0=0x80 | 0x0B)
            prefix = directory / "preview" / "labeled"
            presentation = home.generate(cart_path, prefix, screen=raw, vc_candidate=False,
                                         display_title="Art Label")
            model = Path(f"{prefix}-banner.cgfx").read_bytes()
            _, _, _, atlas = inspect_model(model)
            cart = home.read_cart(str(cart_path), home.CartFormat.p8)
            expected = home.scene.encode(home.screen_image(raw), home.cart_label_art(cart))
            self.assertEqual(model, expected)
            _, preview = home.render(cart, presentation, raw)
            self.assertEqual(preview.tobytes(), home.scene.preview(expected).tobytes())
            # The capture belongs on the CRT. The label retains both halves.
            def pixel(tile_x):
                word, = struct.unpack_from("<H", atlas, tile_x * 64 * 2)
                return tuple((word >> shift) & 15 for shift in (12, 8, 4))

            self.assertEqual(pixel(0), tuple(c >> 4 for c in home.PALETTE[27]))
            self.assertEqual(pixel(16), tuple(c >> 4 for c in home.PALETTE[8]))
            self.assertEqual(pixel(23), tuple(c >> 4 for c in home.PALETTE[31]))
            self.assertEqual(presentation.display_title, "Art Label")
            self.assertEqual(presentation.short_title, "P8VC Game")
            with Image.open(f"{prefix}-banner.png") as image:
                banner = image.convert("RGB")
            with Image.open(f"{prefix}-icon.png") as image:
                icon = image.convert("RGB")
            self.assertEqual(icon, home.render_final_icon(home.cart_label_art(cart)).convert("RGB"))
            # The __label__ art fills the icon (left red, right palette-31 peach).
            red = icon.getpixel((16, 22))
            peach = icon.getpixel((32, 22))
            self.assertGreater(red[0], 220)
            self.assertLess(red[1], 60)
            self.assertGreater(peach[0], 220)
            self.assertGreater(peach[1], 120)
            # Capture fills the CRT while the label stays on the standalone cart.
            crt = banner.getpixel((154, 57))
            self.assertGreater(crt[1], 140)
            self.assertLess(crt[0], 80)
            label_left = banner.getpixel((68, 59))
            self.assertGreater(label_left[0], 220)
            self.assertLess(label_left[1], 60)
            label_right = banner.getpixel((82, 59))
            self.assertGreater(label_right[0], 220)
            self.assertGreater(label_right[1], 120)

    def test_fallback_generation_and_invalid_screen(self):
        from PIL import Image

        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            cart_path = directory / "fallback.p8"
            cart_path.write_text("__lua__\nprint(1)\n", encoding="utf-8")
            empty = directory / "empty.raw"
            empty.write_bytes(b"")
            green = make_raw_screen(directory / "green.raw", palette0=0x80 | 0x0B)
            home.generate(cart_path, directory / "empty", screen=empty, vc_candidate=False)
            home.generate(cart_path, directory / "missing", screen=directory / "missing.raw", vc_candidate=False)
            home.generate(cart_path, directory / "captured", screen=green, vc_candidate=False)
            with Image.open(directory / "empty-banner.png") as image:
                empty_banner = image.convert("RGB")
            with Image.open(directory / "empty-icon.png") as image:
                empty_icon = image.convert("RGB")
            with Image.open(directory / "captured-banner.png") as image:
                captured_banner = image.convert("RGB")
            with Image.open(directory / "captured-icon.png") as image:
                captured_icon = image.convert("RGB")
            # Invalid and empty screen captures both fall back to the standby art.
            self.assertEqual((directory / "missing-banner.png").read_bytes(),
                             (directory / "empty-banner.png").read_bytes())
            self.assertEqual((directory / "missing-icon.png").read_bytes(),
                             (directory / "empty-icon.png").read_bytes())
            # The mesh review shows the standby emblem on the CRT and the
            # twilight sticker on the cartridge, just like the packaged atlas.
            self.assertGreater(min(empty_icon.getpixel((24, 19))), 200)
            standby_crt = empty_banner.getpixel((154, 57))
            self.assertGreater(standby_crt[2], 200)
            cart_center = empty_banner.getpixel((74, 60))
            self.assertLess(cart_center[1], 120)
            cart_stripe = empty_banner.getpixel((74, 67))
            self.assertGreater(cart_stripe[0], 200)
            self.assertLess(cart_stripe[1], 80)
            # Valid capture replaces the CRT and the icon, but never the cart sticker.
            captured_crt = captured_banner.getpixel((154, 57))
            self.assertGreater(captured_crt[1], 140)
            self.assertLess(captured_crt[2], 120)
            captured_icon_pixel = captured_icon.getpixel((24, 19))
            self.assertGreater(captured_icon_pixel[1], 140)
            self.assertLess(captured_icon_pixel[0], 80)
            self.assertEqual(captured_banner.getpixel((74, 60)), cart_center)
            self.assertEqual(captured_banner.getpixel((74, 67)), cart_stripe)

    def test_cli(self):
        from PIL import Image

        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            cart = directory / "cart.p8"
            cart.write_text("__lua__\nprint(1)\n", encoding="utf-8")
            prefix = directory / "cli" / "out"
            title = 'CLI "Title" café'
            result = subprocess.run(
                [sys.executable, "-B", str(ROOT / "aux" / "cia" / "presentation.py"),
                 str(cart), str(prefix), "--profile", "game",
                 "--title", title, "--display-title", "CLI Display",
                 "--publisher", "Pub & Co", "--screen", str(directory / "missing.raw")],
                capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            metadata = json.loads(Path(f"{prefix}-title.json").read_text(encoding="utf-8"))
            self.assertEqual(metadata, {
                "short_title": title,
                "long_title": title,
                "publisher": "Pub & Co",
                "display_title": "CLI Display",
            })
            for suffix, size in [("-icon.png", (48, 48)), ("-banner.png", (256, 128))]:
                with Image.open(f"{prefix}{suffix}") as image:
                    self.assertEqual((image.format, image.mode, image.size),
                                     ("PNG", "RGB", size))
                    image.load()


if __name__ == "__main__":
    unittest.main()
