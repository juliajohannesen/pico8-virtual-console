import os
import subprocess
import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
COMPILER = ROOT / "compiler" / "p8.py"
Z8LUA = sys.argv.pop(1) if len(sys.argv) > 1 else None
HEADER = "pico-8 cartridge // http://www.pico-8.com\nversion 42\n__lua__\n"

sys.path.insert(0, str(ROOT / "compiler" / "shrinko8"))
from media_utils import Image, PixelFormat  # noqa: E402
from pico_cart import CartFormat, MultidimArray, Point, read_cart, write_cart  # noqa: E402


def labelled_cart():
    cart = read_cart(str(ROOT / "carts" / "stdlib.p8"), CartFormat.p8)
    label = MultidimArray(Point(128, 128), 0)
    for y in range(128):
        for x in range(128):
            label[x, y] = ((x // 8) + (y // 8)) % 16
    cart.label = label
    # The PNG writer would try to render the title with its optional font asset.
    cart.meta["title"] = []
    return cart


def write_png_cart(cart, destination, template):
    if not Path(template).exists():
        Image.create(160, 205, PixelFormat.rgba8).save(str(template))
    write_cart(str(destination), cart, CartFormat.png, template_image=str(template))


def lua_section(cart):
    start = cart.index("__lua__\n") + len("__lua__\n")
    end = cart.find("\n__", start)
    return cart[start:end if end >= 0 else len(cart)]


class CompilerTests(unittest.TestCase):
    def compile(self, source, name="cart.p8"):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        cart = root / name
        cart.write_text(source)
        out, debug = root / "game.p8", root / "game.src"
        result = subprocess.run(
            [sys.executable, "-B", str(COMPILER), str(cart), str(out), "--debug-source", str(debug)],
            capture_output=True, text=True,
        )
        return result, cart, out, debug

    def test_preserves_pico8_syntax_and_debug_source(self):
        lua = (
            "local a=0b101\n"
            "a+=1\n"
            "if (a!=6) error('bad')\n"
            "assert(sin(.25)==-1)\n"
        )
        source = HEADER + lua + "__gfx__\nff00\n__label__\n01\n"
        result, _, out, debug = self.compile(source, "my cart.p8")
        self.assertEqual(result.returncode, 0, result.stderr)
        cart = out.read_text()
        self.assertIn("a+=1", cart)
        self.assertNotIn("a = a + (1)", cart)
        self.assertEqual(lua_section(cart), lua.rstrip("\n"))
        self.assertTrue(cart.endswith("0" * 127 + "\n"))
        debug_lines = debug.read_text().splitlines()
        self.assertEqual(debug_lines[0], "my cart.p8")
        self.assertEqual(debug_lines[1:], (HEADER + lua).splitlines())
        self.assertNotIn("__gfx__", debug.read_text())

    def test_include_resolution(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        (root / "lib.lua").write_text("function helper()\n return 41\nend\n")
        (root / "main.p8").write_text(
            HEADER + "#include lib.lua\nlocal a=0x0.0001\na+=0x0.0001\n"
            "assert(helper()==41 and a==0x0.0002)\n"
        )
        out, debug = root / "out.p8", root / "out.src"
        result = subprocess.run(
            [sys.executable, "-B", str(COMPILER), str(root / "main.p8"), str(out),
             "--debug-source", str(debug)],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        cart = out.read_text()
        self.assertNotIn("#include", cart)
        self.assertIn("function helper()", cart)
        self.assertIn("a+=0x0.0001", cart)
        code = root / "code.lua"
        code.write_text(lua_section(cart))
        if Z8LUA:
            run = subprocess.run([Z8LUA, str(code)], capture_output=True, text=True, timeout=5)
            self.assertEqual(run.returncode, 0, run.stderr + run.stdout)

    @unittest.skipUnless(Z8LUA, "z8lua-shell required")
    def test_dialect_runs_in_z8lua(self):
        lua = (
            "local a=0b101\n"
            "a+=1\n"
            "if (a!=6) error('bad')\n"
            "assert(band(7,3)==3 and bnot(0)==-0x0.0001)\n"
            "assert(0x0.0001 + 0x0.0001 == 0x0.0002)\n"
            "assert(sin(.25)==-1 and cos(.5)==-1)\n"
            "?'ok'\n"
        )
        result, _, out, _ = self.compile(HEADER + lua)
        self.assertEqual(result.returncode, 0, result.stderr)
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        code = Path(tmp.name) / "code.lua"
        code.write_text(lua_section(out.read_text()))
        run = subprocess.run([Z8LUA, str(code)], capture_output=True, text=True, timeout=5)
        self.assertEqual(run.returncode, 0, run.stderr + run.stdout)
        self.assertIn("ok", run.stdout)

    def test_depfile_tracks_nested_includes(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        library = root / "lib dir"
        library.mkdir()
        leaf = library / "leaf.lua"
        leaf.write_text("function leaf()\n return 7\nend\n")
        middle = library / "middle.lua"
        middle.write_text("#include leaf.lua\nfunction middle()\n return leaf()\nend\n")
        cart = root / "main.p8"
        cart.write_text(HEADER + "#include lib dir/middle.lua\nassert(middle()==7)\n")
        out, depfile = root / "out cart.p8", root / "out cart.d"
        result = subprocess.run(
            [sys.executable, "-B", str(COMPILER), str(cart), str(out),
             "--depfile", str(depfile)],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        text = depfile.read_text()
        target, separator, dependencies = text.partition(": ")
        self.assertEqual(separator, ": ")
        self.assertEqual(target, str(out).replace(" ", "\\ "))
        tokens = []
        current = ""
        index = 0
        while index < len(dependencies):
            char = dependencies[index]
            if char == "\\" and index + 1 < len(dependencies):
                current += dependencies[index + 1]
                index += 2
            elif char == "$" and index + 1 < len(dependencies) and dependencies[index + 1] == "$":
                current += "$"
                index += 2
            elif char.isspace():
                if current:
                    tokens.append(current)
                    current = ""
                index += 1
            else:
                current += char
                index += 1
        if current:
            tokens.append(current)
        self.assertEqual(
            set(tokens),
            {os.path.normpath(str(cart)), os.path.normpath(str(middle)),
             os.path.normpath(str(leaf))},
        )

        before = out.stat().st_mtime_ns
        leaf.write_text("function leaf()\n return 8\nend\n")
        os.utime(leaf, ns=(before + 1_000_000_000, before + 1_000_000_000))
        result = subprocess.run(
            [sys.executable, "-B", str(COMPILER), str(cart), str(out),
             "--depfile", str(depfile)],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertGreater(out.stat().st_mtime_ns, before)
        self.assertIn("return 8", out.read_text())
        self.assertIn("lib\\ dir/leaf.lua", depfile.read_text())

    def test_missing_lua_section_is_rejected(self):
        source = "pico-8 cartridge // http://www.pico-8.com\nversion 42\n__gfx__\nff00\n"
        result, _, out, _ = self.compile(source)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("__lua__", result.stderr)
        self.assertFalse(out.exists())

    def test_png_cart_conversion_preserves_code_rom_and_label(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        cart = labelled_cart()
        self.assertTrue(any(cart.label.array))
        text_source = root / "library.p8"
        write_cart(str(text_source), cart, CartFormat.p8)
        png_source = root / "library.p8.png"
        write_png_cart(cart, png_source, root / "template.png")

        results = {}
        for kind, source in (("text", text_source), ("png", png_source)):
            out = root / f"{kind}.p8"
            debug = root / f"{kind}.src"
            depfile = root / f"{kind}.d"
            result = subprocess.run(
                [sys.executable, "-B", str(COMPILER), str(source), str(out),
                 "--debug-source", str(debug), "--depfile", str(depfile)],
                capture_output=True, text=True,
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            results[kind] = (out, debug, depfile)
        text_out, text_debug, _ = results["text"]
        png_out, png_debug, png_depfile = results["png"]

        text_cart = read_cart(str(text_out), CartFormat.p8)
        png_cart = read_cart(str(png_out), CartFormat.p8)
        self.assertEqual(png_cart.code, text_cart.code)
        self.assertEqual(bytes(png_cart.rom), bytes(text_cart.rom))
        self.assertEqual(png_cart.label.array, text_cart.label.array)
        self.assertEqual(png_cart.label.array, cart.label.array)
        self.assertTrue(any(png_cart.label.array))
        self.assertEqual(png_out.read_bytes(), text_out.read_bytes())
        self.assertEqual(png_debug.read_text().splitlines()[0], "library.p8.png")
        self.assertEqual(png_debug.read_bytes().split(b"\n", 1)[1],
                         text_debug.read_bytes().split(b"\n", 1)[1])
        self.assertIn(str(png_source), png_depfile.read_text())

        # Content, not the file extension, selects the reader.
        renamed_png = root / "renamed.p8"
        renamed_png.write_bytes(png_source.read_bytes())
        renamed_out = root / "renamed-out.p8"
        result = subprocess.run(
            [sys.executable, "-B", str(COMPILER), str(renamed_png), str(renamed_out)],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(renamed_out.read_bytes(), png_out.read_bytes())

        text_named_png = root / "text.png"
        text_named_png.write_bytes(text_source.read_bytes())
        text_named_out = root / "text-named-out.p8"
        result = subprocess.run(
            [sys.executable, "-B", str(COMPILER), str(text_named_png), str(text_named_out)],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(text_named_out.read_bytes(), text_out.read_bytes())

    def test_png_cart_errors_are_clear_one_line_messages(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        out = root / "out.p8"

        def run(source, env=None):
            return subprocess.run(
                [sys.executable, "-B", str(COMPILER), str(source), str(out)],
                capture_output=True, text=True, env=env,
            )

        wrong_size = root / "wrong-size.p8.png"
        Image.create(64, 64, PixelFormat.rgba8).save(str(wrong_size))
        result = run(wrong_size)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("160x205", result.stderr)
        self.assertEqual(len(result.stderr.strip().splitlines()), 1)
        self.assertFalse(out.exists())

        corrupt = root / "corrupt.p8.png"
        corrupt.write_bytes(b"\x89PNG\r\n\x1a\nnot a png")
        result = run(corrupt)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("corrupt", result.stderr.lower())
        self.assertEqual(len(result.stderr.strip().splitlines()), 1)
        self.assertFalse(out.exists())

        full = root / "full.png"
        Image.create(160, 205, PixelFormat.rgba8).save(str(full))
        full_data = full.read_bytes()
        truncated = root / "truncated.png"
        truncated.write_bytes(full_data[:len(full_data) // 2])
        result = run(truncated)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("truncated", result.stderr.lower())
        self.assertEqual(len(result.stderr.strip().splitlines()), 1)
        self.assertFalse(out.exists())

        no_pillow_png = root / "cart.p8.png"
        no_pillow_png.write_bytes(full_data)
        fake = root / "fake-pil"
        fake.mkdir()
        (fake / "PIL.py").write_text("raise ImportError('simulated missing Pillow')\n")
        env = os.environ.copy()
        existing = env.get("PYTHONPATH")
        env["PYTHONPATH"] = str(fake) + (os.pathsep + existing if existing else "")
        result = run(no_pillow_png, env=env)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Pillow", result.stderr)
        self.assertEqual(len(result.stderr.strip().splitlines()), 1)
        self.assertFalse(out.exists())


if __name__ == "__main__":
    unittest.main()
