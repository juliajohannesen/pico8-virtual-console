import subprocess
import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
COMPILER = ROOT / "compiler" / "p8.py"
Z8LUA = sys.argv.pop(1) if len(sys.argv) > 1 else None
HEADER = "pico-8 cartridge // http://www.pico-8.com\nversion 42\n__lua__\n"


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

    def test_missing_lua_section_is_rejected(self):
        source = "pico-8 cartridge // http://www.pico-8.com\nversion 42\n__gfx__\nff00\n"
        result, _, out, _ = self.compile(source)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("__lua__", result.stderr)
        self.assertFalse(out.exists())


if __name__ == "__main__":
    unittest.main()
