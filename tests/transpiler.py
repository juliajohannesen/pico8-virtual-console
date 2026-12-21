import subprocess
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "compiler"))
from p8 import transpile

LUA = sys.argv.pop(1) if len(sys.argv) > 1 else None
HEADER = "pico-8 cartridge // http://www.pico-8.com\nversion 42\n__lua__\n"


class TranspilerTests(unittest.TestCase):
    def test_cart_boundaries(self):
        gfx = "__gfx__\r\n" + "ff"*64 + "\r\n__label__\r\n00\r\n"
        source = HEADER + "x+=0b101\r\n" + gfx
        output = transpile(source)
        self.assertTrue(output.startswith(HEADER))
        self.assertTrue(output.endswith(gfx))
        self.assertEqual(output.count("\n"), source.count("\n"))
        self.assertIn("x = x + (5)", output)

    def test_literals_and_comments(self):
        code = '''local x = "!= // += 0b111 @"
local y = [=[if (x) x+=2
-- @a]=]
--[[ hi
x += 5 ]]
-- x != y
'''
        self.assertEqual(transpile(HEADER+code), HEADER+code)
        self.assertIn("-- ignored +=", transpile(HEADER+"x=1 // ignored +="))

    def test_locations(self):
        for code in ("x +=", "x = [=[abc", "x = 'abc", "if a", "x = 1 & 2"):
            with self.subTest(code=code), self.assertRaisesRegex(ValueError, "^5:"):
                transpile(HEADER+"-- line 4\n"+code)

    @unittest.skipUnless(LUA, "Lua 5.1 or LuaJIT required")
    def test_execute(self):
        code = r'''
local flr=math.floor
local function peek(x) return x*2 end
local a=0b101
a*=2+3
assert(a==25)
a\=3
assert(a==8)
assert(7\2*2==6 and -7\2==-4 and 3+8\3^2==3)
assert(@(a+1)+1==19 and @a+1==17)
local t={x=2, [3]=4}
local calls=0
local function get() calls+=1 return t end
local function key() calls+=1 return 3 end
get()[key()] += 1+2
get().x *= 2+1
assert(calls==3 and t[3]==7 and t.x==6)
local word="a"
word..="b"
assert(word=="ab")
if (a!=8) error("wrong") else a-=1 // keep this comment
while (a<10) a+=1
assert(a==10)
local function f(x)
 if (x) return
 a+=1
end
f(true)
assert(a==10)
if (a==10) then
 a+=2
end
assert(a==12)
'''
        output = transpile(HEADER+code)[len(HEADER):]
        self.assertEqual(output.count("\n"), code.count("\n"))
        result = subprocess.run([LUA, "-"], input=output, text=True, capture_output=True, timeout=5)
        self.assertEqual(result.returncode, 0, result.stderr + output)


if __name__ == "__main__":
    unittest.main()
