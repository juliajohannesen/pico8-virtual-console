"""Backend metadata validation, defaults and custom icon normalization tests."""
from importlib.util import find_spec
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "aux" / "cia"))
import metadata as meta
import icon as custom_icon


class MetadataRules(unittest.TestCase):
    def test_defaults_and_fixed_runtime_identity(self):
        self.assertEqual(
            meta.resolve_game(),
            meta.Metadata("P8VC Game", "P8VC", "P8VCGame", "P8VG", "0xF8C73"),
        )
        self.assertEqual(meta.resolve_game().product_code_full, "CTR-H-P8VG")
        self.assertEqual(meta.resolve_game().unique_id_value, 0xF8C73)
        self.assertEqual(
            meta.resolve_runtime(),
            meta.Metadata("P8VC Starfall", "P8VC", "P8VCRun", "P8VR", "0xF8C72"),
        )
        self.assertEqual(meta.resolve_runtime().product_code_full, "CTR-H-P8VR")
        # Runtime identity ignores selected-game overrides.
        self.assertEqual(
            meta.resolve_metadata(
                "runtime", game_title="Other", game_product_code="ZZZZ", game_unique_id="0x1"
            ),
            meta.resolve_runtime(),
        )

    def test_title_precedence_and_publisher(self):
        self.assertEqual(meta.resolve_game().display_title, "P8VC Game")
        self.assertEqual(meta.resolve_game(cia_title="Legacy").display_title, "Legacy")
        chosen = meta.resolve_game(game_title="Chosen", cia_title="Legacy")
        self.assertEqual(chosen.display_title, "Chosen")
        custom = meta.resolve_game(
            game_title='A "quoted" $title & café',
            game_publisher="Pub & Co",
        )
        self.assertEqual(custom.display_title, 'A "quoted" $title & café')
        self.assertEqual(custom.publisher, "Pub & Co")
        with self.assertRaisesRegex(meta.MetadataError, "game_title.*must not be empty"):
            meta.resolve_game(game_title="   ", cia_title="Legacy")
        with self.assertRaisesRegex(meta.MetadataError, "game_publisher.*must not be empty"):
            meta.resolve_game(game_publisher="")
        with self.assertRaisesRegex(meta.MetadataError, "cia_title.*printable"):
            meta.resolve_game(cia_title="Bad\nTitle")

    def test_display_publisher_utf16_limits_and_printability(self):
        sixty_three = "a" * 63
        self.assertEqual(meta.validate_display_title(sixty_three), sixty_three)
        self.assertEqual(meta.validate_publisher(sixty_three), sixty_three)
        with self.assertRaisesRegex(meta.MetadataError, "limit of 63"):
            meta.validate_display_title("a" * 64)
        with self.assertRaisesRegex(meta.MetadataError, "limit of 63"):
            meta.validate_publisher("p" * 64)
        # Supplementary characters count as two UTF-16 code units.
        self.assertEqual(meta.validate_display_title("a" * 61 + "🚀"), "a" * 61 + "🚀")
        with self.assertRaisesRegex(meta.MetadataError, "64 UTF-16 code units"):
            meta.validate_display_title("a" * 62 + "🚀")
        for value in ("", "   ", "bad\ntitle", "bad\ttitle", "bad\x00title"):
            with self.assertRaises(meta.MetadataError):
                meta.validate_display_title(value)
            with self.assertRaises(meta.MetadataError):
                meta.validate_publisher(value)

    def test_internal_title_rules(self):
        self.assertEqual(
            meta.validate_internal_title("P8VC Game-1.0_v2"),
            "P8VC Game-1.0_v2",
        )
        self.assertEqual(meta.validate_internal_title("x" * 64), "x" * 64)
        for value in ("", "   ", "x" * 65, "Bad:Title", "Bad/Title", "Café", "Line\nBreak", "Tab\tTitle"):
            with self.assertRaises(meta.MetadataError):
                meta.validate_internal_title(value)

    def test_product_code_rules(self):
        self.assertEqual(meta.normalize_product_code("P8VG"), "P8VG")
        self.assertEqual(meta.normalize_product_code("ab12"), "AB12")
        self.assertEqual(meta.normalize_product_code("CTR-H-AB12"), "AB12")
        self.assertEqual(meta.normalize_product_code("ctr-h-Ab12"), "AB12")
        for value in ("", "ABC", "ABCDE", "AB-D", "CTR-H-", "CTR-H-CTR-H-ABCD", "éééé", " P8VG"):
            with self.assertRaises(meta.MetadataError):
                meta.normalize_product_code(value)

    def test_unique_id_rules(self):
        self.assertEqual(meta.validate_unique_id("0xF8C73"), ("0xF8C73", 0xF8C73))
        self.assertEqual(meta.validate_unique_id("0xf8c73"), ("0xF8C73", 0xF8C73))
        self.assertEqual(meta.validate_unique_id("F8C73"), ("0xF8C73", 0xF8C73))
        self.assertEqual(meta.validate_unique_id("0x000AB"), ("0x000AB", 0xAB))
        self.assertEqual(meta.validate_unique_id("0xFFFFF"), ("0xFFFFF", 0xFFFFF))
        self.assertEqual(meta.validate_unique_id("0"), ("0x00000", 0))
        for value in ("0xF8C71", "0xF8C72"):
            with self.assertRaisesRegex(meta.MetadataError, "reserved"):
                meta.validate_unique_id(value)
        for value in ("", "0x", "0x100000", "0xG", "P8VG", "-1", " 0xF8C73"):
            with self.assertRaises(meta.MetadataError):
                meta.validate_unique_id(value)

    def test_rsf_template_rendering(self):
        template = ROOT / "aux" / "cia" / "title.rsf.in"
        metadata = meta.resolve_game(
            game_internal_title="My_Game-1.0",
            game_product_code="ctr-h-ab12",
            game_unique_id="0x000f8c73",
        )
        rendered = meta.render_rsf(template, metadata)
        self.assertIn("Title: My_Game-1.0\n", rendered)
        self.assertIn("ProductCode: CTR-H-AB12\n", rendered)
        self.assertIn("UniqueId: 0xF8C73\n", rendered)
        self.assertIn("Logo: Homebrew\n", rendered)
        self.assertNotIn("@", rendered)
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "nested" / "game.rsf"
            meta.write_rsf(template, output, metadata)
            self.assertEqual(output.read_text(encoding="utf-8"), rendered)

    def test_cli_resolve_and_errors(self):
        def run(*arguments):
            return subprocess.run(
                [sys.executable, "-B", str(ROOT / "aux" / "cia" / "metadata.py"), *arguments],
                capture_output=True,
                text=True,
                encoding="utf-8",
            )

        title = 'A "quoted" $title & café'
        result = run(
            "resolve",
            "--mode",
            "game",
            f"--game-title={title}",
            "--cia-title=Legacy",
            "--game-publisher=Studio & Co",
            "--game-product-code=ctr-h-ab12",
            "--game-unique-id=0x12345",
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(
            result.stdout.splitlines(),
            [title, "Studio & Co", "P8VCGame", "CTR-H-AB12", "0x12345"],
        )
        runtime = run("resolve", "--mode", "runtime", "--game-title=Ignored")
        self.assertEqual(runtime.returncode, 0, runtime.stderr)
        self.assertEqual(
            runtime.stdout.splitlines(),
            ["P8VC Starfall", "P8VC", "P8VCRun", "CTR-H-P8VR", "0xF8C72"],
        )
        bad = run("resolve", "--game-unique-id=0xF8C71")
        self.assertNotEqual(bad.returncode, 0)
        self.assertEqual(bad.stdout, "")
        self.assertIn("0xF8C71", bad.stderr)
        self.assertIn("reserved", bad.stderr)
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "game.rsf"
            result = run(
                "rsf",
                "--output",
                str(output),
                "--game-internal-title=My_Game",
                "--game-product-code=ab12",
                "--game-unique-id=0x12345",
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            text = output.read_text(encoding="utf-8")
            self.assertIn("Title: My_Game\n", text)
            self.assertIn("ProductCode: CTR-H-AB12\n", text)
            self.assertIn("UniqueId: 0x12345\n", text)


@unittest.skipUnless(find_spec("PIL"), "run with Pillow-enabled Python for icon checks")
class CustomIcon(unittest.TestCase):
    def test_normalizes_to_48x48_png(self):
        from PIL import Image

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "source.png"
            Image.new("RGBA", (96, 64), (10, 20, 30, 128)).save(source)
            output = root / "nested" / "custom.png"
            custom_icon.normalize_icon(source, output)
            with Image.open(output) as image:
                self.assertEqual(image.format, "PNG")
                self.assertEqual(image.size, (48, 48))
                self.assertEqual(image.mode, "RGBA")
            rgb_source = root / "rgb.png"
            Image.new("RGB", (48, 48), (1, 2, 3)).save(rgb_source)
            rgb_output = root / "rgb-normalized.png"
            custom_icon.normalize_icon(rgb_source, rgb_output)
            with Image.open(rgb_output) as image:
                self.assertEqual((image.format, image.size, image.mode), ("PNG", (48, 48), "RGB"))

            cli_output = root / "cli.png"
            result = subprocess.run(
                [sys.executable, "-B", str(ROOT / "aux" / "cia" / "icon.py"),
                 str(source), str(cli_output)],
                capture_output=True,
                text=True,
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("P8VC_PROGRESS cia.custom-icon", result.stdout)
            self.assertTrue(cli_output.is_file())

            corrupt = root / "corrupt.png"
            corrupt.write_bytes(b"not an image")
            bad = subprocess.run(
                [sys.executable, "-B", str(ROOT / "aux" / "cia" / "icon.py"),
                 str(corrupt), str(root / "bad.png")],
                capture_output=True,
                text=True,
            )
            self.assertNotEqual(bad.returncode, 0)
            self.assertIn("cannot decode custom icon", bad.stderr)
            self.assertFalse((root / "bad.png").exists())


if __name__ == "__main__":
    unittest.main()
