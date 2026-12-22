#!/usr/bin/env python3
"""Tests for builder/standalone/cart_info.py (cartridge metadata autofill)."""

from importlib.util import find_spec, spec_from_file_location, module_from_spec
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "builder" / "standalone" / "cart_info.py"
HEADER = "pico-8 cartridge // http://www.pico-8.com\nversion 42\n__lua__\n"

sys.path.insert(0, str(ROOT / "compiler" / "shrinko8"))
sys.path.insert(0, str(ROOT / "compiler"))
sys.path.insert(0, str(ROOT / "aux" / "cia"))
sys.path.insert(0, str(ROOT / "builder" / "standalone"))
import metadata as cia_metadata  # noqa: E402
import cart_info  # noqa: E402
from pico_cart import (  # noqa: E402
    CartFormat,
    MultidimArray,
    Point,
    read_cart,
    read_cart_from_source,
    write_cart,
)
from pico_defs import from_p8str  # noqa: E402


def run_cart_info(cart, icon_out=None, env=None):
    command = [sys.executable, "-B", str(SCRIPT), "--cart", str(cart)]
    if icon_out is not None:
        command += ["--icon-out", str(icon_out)]
    return subprocess.run(command, capture_output=True, env=env, timeout=60)


def parse_success(result):
    assert result.returncode == 0, result.stderr.decode("utf-8", "replace")
    text = result.stdout.decode("utf-8")
    lines = text.splitlines()
    assert len(lines) == 1, f"expected one JSON line, got {lines!r}"
    return json.loads(lines[0])


def write_text_cart(path, lua_lines, meta_lines=None):
    source = HEADER + "\n".join(lua_lines) + "\nprint(1)\n"
    if meta_lines is not None:
        source += "__meta:title__\n" + "\n".join(meta_lines) + "\n"
    Path(path).write_text(source, encoding="utf-8")
    return Path(path)


class MetadataTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def describe_source(self, lua_lines, meta_lines=None):
        cart = write_text_cart(self.root / "cart.p8", lua_lines, meta_lines)
        return parse_success(run_cart_info(cart))

    def test_title_and_author_parsing(self):
        info = self.describe_source(["-- ~celeste~", "-- by matt thorson + noel berry"])
        self.assertEqual(info["title"], "Celeste")
        self.assertEqual(info["developer"], "matt thorson + noel berry")
        self.assertEqual(info["internal_title"], "Celeste")

        info = self.describe_source(["-- violet tide"])
        self.assertEqual(info["title"], "Violet Tide")
        self.assertEqual(info["developer"], "")
        self.assertEqual(info["internal_title"], "VioletTide")

        info = self.describe_source(["-- it's"])
        self.assertEqual(info["title"], "It's")
        self.assertEqual(info["internal_title"], "Its")

        info = self.describe_source(["-- what?"])
        self.assertEqual(info["title"], "What?")
        info = self.describe_source(["-- wow!"])
        self.assertEqual(info["title"], "Wow!")
        info = self.describe_source(["-- (hello)"])
        self.assertEqual(info["title"], "Hello)")

        # Existing capitalisation is preserved.
        info = self.describe_source(["-- StarFall", "-- by Jane DOE"])
        self.assertEqual(info["title"], "StarFall")
        self.assertEqual(info["developer"], "Jane DOE")

        # A second line that is not a comment yields no developer.
        info = self.describe_source(["-- Solo"])
        self.assertEqual(info["title"], "Solo")
        self.assertEqual(info["developer"], "")

        # No title at all falls back to empty title and the default internal title.
        info = self.describe_source(["print(1)"])
        self.assertEqual(info["title"], "")
        self.assertEqual(info["developer"], "")
        self.assertEqual(info["internal_title"], "P8VCGame")

        # __meta:title__ overrides the Lua comment title and byline.
        info = self.describe_source(
            ["-- ignored title", "-- ignored author"],
            ["meta title", "by Meta Author"],
        )
        self.assertEqual(info["title"], "Meta Title")
        self.assertEqual(info["developer"], "Meta Author")
        self.assertEqual(info["internal_title"], "MetaTitle")

    def test_generated_ids(self):
        # Pinned: changing these would make rebuilt games install as new titles.
        info = self.describe_source(["-- ~celeste~", "-- by matt thorson + noel berry"])
        self.assertEqual((info["product_code"], info["unique_id"]), ("CELE", "0xFB632"))
        info = self.describe_source(["-- orrery"])
        self.assertEqual((info["product_code"], info["unique_id"]), ("ORRE", "0xF8CAF"))

        # Case and spacing do not matter; the name and the author both do.
        unique, code = cia_metadata.generate_unique_id, cia_metadata.generate_product_code
        self.assertEqual(unique("Star  Fall", "Jane"), unique("star fall", " JANE "))
        self.assertNotEqual(unique("Star Fall", "Jane"), unique("Star Fall", "Joe"))
        self.assertNotEqual(unique("Star Fall", "Jane"), unique("Star Falls", "Jane"))
        self.assertNotEqual(unique("ab", "c"), unique("a", "bc"))

        # Untitled carts use their file name, whichever format they are in.
        names = {}
        for filename in ("my game.p8", "other game.p8"):
            cart = write_text_cart(self.root / filename, ["print(1)"])
            names[filename] = parse_success(run_cart_info(cart))
        self.assertEqual(names["my game.p8"]["unique_id"], unique("my game"))
        self.assertNotEqual(names["my game.p8"]["unique_id"], names["other game.p8"]["unique_id"])
        self.assertEqual(names["my game.p8"]["product_code"], "MYGA")
        for name in ("my game.p8.png", "my game.PNG", "my game.p8"):
            self.assertEqual(cart_info.cart_name("", name), "my game")

        # Short and non-Latin names are still valid, stable and distinct.
        self.assertTrue(code("Go").startswith("GO"))
        self.assertNotEqual(code("\u661f"), code("\u6708"))
        shared = int(cia_metadata.DEFAULT_UNIQUE_ID, 16)
        seen = set()
        for index in range(60000):
            value = int(unique(f"game {index}"), 16)
            seen.add(value)
        self.assertGreaterEqual(min(seen), 0xF8000)
        self.assertLessEqual(max(seen), 0xFEFFF)
        self.assertFalse(seen & {shared, *cia_metadata.RESERVED_UNIQUE_IDS})
        self.assertGreater(len(seen), 24000)  # Well spread over 28,672 slots.
        for name in ("Go", "\u661f", "", "a-b c!", "\u00c9clair"):
            self.assertEqual(cia_metadata.normalize_product_code(code(name)), code(name))
            cia_metadata.validate_unique_id(unique(name))

    def test_developer_prefixes_and_rejection(self):
        for line, expected in (
            ("by Jane DOE", "Jane DOE"),
            ("By: Jane Doe", "Jane Doe"),
            ("by:Jane Doe", "Jane Doe"),
            ("(c) Jane Doe", "Jane Doe"),
            ("(C) Jane Doe", "Jane Doe"),
            ("made by Jane Doe", "Jane Doe"),
            ("made by: Jane Doe", "Jane Doe"),
            ("Author: Jane Doe", "Jane Doe"),
            ("author : Jane Doe", "Jane Doe"),
            ("Byron Smith", "Byron Smith"),
            ("Studio & Co", "Studio & Co"),
        ):
            with self.subTest(line=line):
                info = self.describe_source(["-- Title", "-- " + line])
                self.assertEqual(info["developer"], expected)

        # The © prefix is handled directly as well; PICO-8's own character set
        # has no copyright sign to put into a text cartridge.
        spec = spec_from_file_location("cart_info_module", SCRIPT)
        module = module_from_spec(spec)
        spec.loader.exec_module(module)
        self.assertEqual(module.parse_developer_line("© Jane Doe"), "Jane Doe")
        self.assertEqual(module.parse_developer_line("by"), "")
        self.assertEqual(module.parse_developer_line("author:"), "")
        self.assertEqual(module.parse_title_line("~~~"), "")
        self.assertEqual(module.parse_title_line(""), "")

        for line in (
            "local x = 1",
            "x = 1",
            "a += 1",
            'print("hi")',
            "function f() end",
            "if x then end",
            "for i=1,10 do",
            "https://example.com/game",
            "http://example.com/?a=b",
            "www.example.com",
            "-- comment",
            "return 1",
        ):
            with self.subTest(line=line):
                info = self.describe_source(["-- Title", "-- " + line])
                self.assertEqual(info["developer"], "")

    def test_limits_and_internal_title_validity(self):
        long_title = "A" + "b" * 100
        long_developer = "d" * 100
        info = self.describe_source(["-- " + long_title, "-- by " + long_developer])
        self.assertLessEqual(len(info["title"].encode("utf-16-le")) // 2, 63)
        self.assertLessEqual(len(info["developer"].encode("utf-16-le")) // 2, 63)
        self.assertEqual(info["title"], "A" + "b" * 62)
        self.assertEqual(info["developer"], "d" * 63)
        self.assertEqual(cia_metadata.validate_display_title(info["title"]), info["title"])
        self.assertEqual(cia_metadata.validate_publisher(info["developer"]), info["developer"])
        self.assertLessEqual(len(info["internal_title"]), 64)
        self.assertEqual(
            cia_metadata.validate_internal_title(info["internal_title"]), info["internal_title"]
        )

        unusual = self.describe_source(["-- A/B:C ♥ " + "Z" * 80])
        for field in ("title", "developer", "internal_title"):
            self.assertIsInstance(unusual[field], str)
        self.assertEqual(
            cia_metadata.validate_display_title(unusual["title"]), unusual["title"]
        )
        self.assertEqual(
            cia_metadata.validate_internal_title(unusual["internal_title"]),
            unusual["internal_title"],
        )
        self.assertEqual(unusual["internal_title"], "ABC" + "Z" * 55)

        only_symbols = self.describe_source(["-- ♥♥♥"])
        self.assertEqual(only_symbols["title"], "")
        self.assertEqual(only_symbols["internal_title"], "P8VCGame")

    def test_utf8_output_and_special_characters(self):
        cart = write_text_cart(
            self.root / "special.p8",
            ["-- star ♥ fire", "-- by Studio & Co"],
        )
        env = os.environ.copy()
        env["PYTHONIOENCODING"] = "cp1252"
        result = run_cart_info(cart, env=env)
        self.assertEqual(result.returncode, 0, result.stderr.decode("utf-8", "replace"))
        self.assertIn("♥".encode("utf-8"), result.stdout)
        info = parse_success(result)
        self.assertEqual(info["title"], "Star ♥ Fire")
        self.assertEqual(info["developer"], "Studio & Co")
        self.assertEqual(info["internal_title"], "StarFire")

        cart = write_text_cart(
            self.root / "quotes.p8",
            ['-- rock & "roll"!', "-- by A & B"],
        )
        info = parse_success(run_cart_info(cart))
        self.assertEqual(info["title"], 'Rock & "roll"!')
        self.assertEqual(info["developer"], "A & B")

    def test_text_cart_without_label_reports_no_icon(self):
        cart = write_text_cart(self.root / "plain.p8", ["-- plain cart"])
        icon_out = self.root / "out" / "icon.png"
        info = parse_success(run_cart_info(cart, icon_out))
        self.assertEqual(info["title"], "Plain Cart")
        self.assertEqual(info["developer"], "")
        self.assertEqual(info["internal_title"], "PlainCart")
        self.assertEqual(info["icon"], False)
        self.assertEqual(info["icon_source"], "none")
        self.assertFalse(icon_out.exists())

    def test_errors_are_one_line_and_exit_one(self):
        cases = []
        cases.append(("missing", self.root / "missing.p8", b""))
        no_lua = self.root / "no_lua.p8"
        no_lua.write_text("pico-8 cartridge // http://www.pico-8.com\nversion 42\n__gfx__\n",
                          encoding="utf-8")
        cases.append(("no_lua", no_lua, b""))
        corrupt = self.root / "corrupt.p8.png"
        corrupt.write_bytes(b"\x89PNG\r\n\x1a\nnot a png")
        cases.append(("corrupt", corrupt, b""))
        if find_spec("PIL"):
            from media_utils import Image, PixelFormat

            wrong = self.root / "wrong.png"
            Image.create(64, 64, PixelFormat.rgba8).save(str(wrong))
            cases.append(("wrong_size", wrong, b""))

        for name, cart, _ in cases:
            with self.subTest(name=name):
                icon_out = self.root / (name + "-icon.png")
                result = run_cart_info(cart, icon_out)
                self.assertEqual(result.returncode, 1)
                self.assertEqual(result.stdout, b"")
                stderr = result.stderr.decode("utf-8", "replace").strip().splitlines()
                self.assertEqual(len(stderr), 1, result.stderr)
                self.assertTrue(stderr[0])
                self.assertFalse(icon_out.exists())

        # Missing required arguments are also a single-line failure.
        result = subprocess.run(
            [sys.executable, "-B", str(SCRIPT)],
            capture_output=True, timeout=60,
        )
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stdout, b"")
        stderr = result.stderr.decode("utf-8", "replace").strip().splitlines()
        self.assertEqual(len(stderr), 1, result.stderr)


@unittest.skipUnless(find_spec("PIL"), "Pillow is required for artwork tests")
class ArtworkTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def make_labelled_cart(self):
        cart = read_cart_from_source(HEADER + "-- Sunset Drift\n-- by Pixel Lab\nprint(1)\n")
        label = MultidimArray(Point(128, 128), 0)
        for y in range(128):
            for x in range(128):
                label[x, y] = ((x // 8) + (y // 8)) % 16
        cart.label = label
        return cart

    def test_text_and_png_cart_label_icons_match_build(self):
        from PIL import Image
        from media_utils import Image as CartImage, PixelFormat
        import presentation as home

        cart = self.make_labelled_cart()
        expected = home.render_final_icon(home.cart_label_art(cart)).convert("RGB")
        text_path = self.root / "sunset.p8"
        write_cart(str(text_path), cart, CartFormat.p8)
        template = self.root / "template.png"
        CartImage.create(160, 205, PixelFormat.rgba8).save(str(template))
        png_path = self.root / "sunset.p8.png"
        # The PNG writer needs its optional font asset to draw a title; the
        # title and byline still live in the compressed Lua code.
        cart.meta["title"] = []
        write_cart(str(png_path), cart, CartFormat.png, template_image=str(template))

        for kind, source in (("text", text_path), ("png", png_path)):
            with self.subTest(kind=kind):
                out_dir = self.root / kind
                out_dir.mkdir()
                icon_out = out_dir / "icon.png"
                info = parse_success(run_cart_info(source, icon_out))
                self.assertEqual(info["title"], "Sunset Drift")
                self.assertEqual(info["developer"], "Pixel Lab")
                self.assertEqual(info["internal_title"], "SunsetDrift")
                self.assertEqual(info["icon"], True)
                self.assertEqual(info["icon_source"], "label")
                self.assertTrue(icon_out.is_file())
                self.assertEqual([p.name for p in out_dir.iterdir()], ["icon.png"])
                with Image.open(icon_out) as image:
                    self.assertEqual((image.format, image.mode, image.size), ("PNG", "RGB", (48, 48)))
                    self.assertEqual(image.convert("RGB").tobytes(), expected.tobytes())

    def test_starfall_emblem_icon(self):
        from PIL import Image
        import presentation as home

        icon_out = self.root / "starfall-icon.png"
        info = parse_success(run_cart_info(ROOT / "carts" / "starfall.p8", icon_out))
        self.assertEqual(info["title"], "Starfall")
        self.assertEqual(info["developer"], "")
        self.assertEqual(info["internal_title"], "Starfall")
        self.assertEqual(info["icon"], True)
        self.assertEqual(info["icon_source"], "emblem")
        cart = read_cart(str(ROOT / "carts" / "starfall.p8"), CartFormat.p8)
        expected = home.render_final_icon(home.cart_label_art(cart)).convert("RGB")
        with Image.open(icon_out) as image:
            self.assertEqual((image.format, image.mode, image.size), ("PNG", "RGB", (48, 48)))
            self.assertEqual(image.convert("RGB").tobytes(), expected.tobytes())

    def test_cart_without_label_art_writes_no_icon_file(self):
        info = parse_success(run_cart_info(ROOT / "carts" / "graphics.p8"))
        self.assertEqual(info["title"], "Violet Tide")
        self.assertEqual(info["icon"], False)
        self.assertEqual(info["icon_source"], "none")
        out_dir = self.root / "none"
        out_dir.mkdir()
        icon_out = out_dir / "icon.png"
        info = parse_success(run_cart_info(ROOT / "carts" / "graphics.p8", icon_out))
        self.assertFalse(info["icon"])
        self.assertEqual(list(out_dir.iterdir()), [])


if __name__ == "__main__":
    unittest.main()
