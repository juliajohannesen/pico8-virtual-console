"""HOME Menu metadata runs on the host. Pillow enables PNG checks as well."""
from importlib.util import find_spec
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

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
                             ["game-banner.png", "game-icon.png", "game-title.json"])
            metadata = json.loads(files[2].read_text(encoding="utf-8"))
            self.assertEqual(metadata, {
                "short_title": title,
                "long_title": title,
                "publisher": "P8VC",
                "display_title": title,
            })
            for file, size in [(files[0], (256, 128)), (files[1], (48, 48))]:
                with Image.open(file) as image:
                    self.assertEqual((image.format, image.mode, image.size),
                                     ("PNG", "RGB", size))
                    image.load()
            original = [file.read_bytes() for file in files]
            home.generate(cart, prefix, profile="runtime", title=title)
            self.assertEqual(original, [file.read_bytes() for file in files])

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
            presentation = home.generate(cart_path, prefix, screen=raw,
                                         display_title="Art Label")
            self.assertEqual(presentation.display_title, "Art Label")
            self.assertEqual(presentation.short_title, "P8VC Game")
            with Image.open(f"{prefix}-banner.png") as image:
                banner = image.convert("RGB")
            with Image.open(f"{prefix}-icon.png") as image:
                icon = image.convert("RGB")
            # The __label__ art fills the icon (left red, right palette-31 peach).
            red = icon.getpixel((16, 22))
            peach = icon.getpixel((32, 22))
            self.assertGreater(red[0], 220)
            self.assertLess(red[1], 60)
            self.assertGreater(peach[0], 220)
            self.assertGreater(peach[1], 120)
            # Capture fills the CRT while the label stays on the slotted cart.
            crt = banner.getpixel((145, 38))
            self.assertGreater(crt[1], 140)
            self.assertLess(crt[0], 80)
            label_left = banner.getpixel((76, 40))
            self.assertGreater(label_left[0], 220)
            self.assertLess(label_left[1], 60)
            label_right = banner.getpixel((94, 40))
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
            home.generate(cart_path, directory / "empty", screen=empty)
            home.generate(cart_path, directory / "missing", screen=directory / "missing.raw")
            home.generate(cart_path, directory / "captured", screen=green)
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
            # Standby emblem on CRT + icon, twilight sticker on the slotted cart.
            self.assertGreater(min(empty_icon.getpixel((24, 19))), 200)
            standby_crt = empty_banner.getpixel((145, 38))
            self.assertGreater(standby_crt[2], 200)
            cart_center = empty_banner.getpixel((84, 40))
            self.assertLess(cart_center[1], 120)
            cart_stripe = empty_banner.getpixel((74, 48))
            self.assertGreater(cart_stripe[0], 200)
            self.assertLess(cart_stripe[1], 80)
            # Valid capture replaces the CRT and the icon, but never the cart sticker.
            captured_crt = captured_banner.getpixel((145, 38))
            self.assertGreater(captured_crt[1], 140)
            self.assertLess(captured_crt[2], 120)
            captured_icon_pixel = captured_icon.getpixel((24, 19))
            self.assertGreater(captured_icon_pixel[1], 140)
            self.assertLess(captured_icon_pixel[0], 80)
            self.assertEqual(captured_banner.getpixel((84, 40)), cart_center)
            self.assertEqual(captured_banner.getpixel((74, 48)), cart_stripe)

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
