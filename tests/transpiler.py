import subprocess
import sys
import unittest
from tempfile import TemporaryDirectory
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "compiler"))
from p8 import transpile

LUA = sys.argv.pop(1) if len(sys.argv) > 1 else None
HEADER = "pico-8 cartridge // http://www.pico-8.com\nversion 42\n__lua__\n"


class TranspilerTests(unittest.TestCase):
    def test_debug_source(self):
        with TemporaryDirectory() as tmp:
            cart = Path(tmp) / "my cart.p8"
            out, debug = Path(tmp) / "game.p8", Path(tmp) / "game.src"
            code = HEADER.encode() + b"x+=1\r\n"
            cart.write_bytes(code + b"__gfx__\n" + b"0"*128)
            compiler = Path(__file__).resolve().parents[1] / "compiler" / "p8.py"
            subprocess.run([sys.executable, compiler, cart, out, "--debug-source", debug], check=True)
            self.assertEqual(debug.read_bytes(), b"my cart.p8\n" + code)
            self.assertIn(b"x = x + (1)", out.read_bytes())

    def test_cart_boundaries(self):
        gfx = "__gfx__\r\n" + "ff"*64 + "\r\n__label__\r\n00\r\n"
        source = HEADER + "x+=0b101\r\n" + gfx
        output = transpile(source)
        self.assertTrue(output.startswith(HEADER))
        self.assertTrue(output.endswith(gfx))
        self.assertEqual(output.count("\n"), source.count("\n"))
        self.assertIn("x = x + (5)", output)

    def test_literals_and_comments(self):
        code = '''local x = "!= // += 0b111 @ ? ^^ <<> ~"
local y = [=[if (x) x+=2
-- @a]=]
--[[ hi
x += 5 ]]
-- x != y
'''
        self.assertEqual(transpile(HEADER+code), HEADER+code)
        self.assertIn("-- ignored +=", transpile(HEADER+"x=1 // ignored +="))

    @unittest.skipUnless(LUA, "Lua 5.1 or LuaJIT required")
    def test_dialect_in_runtime(self):
        code = r'''
local function check(ok)
 if not ok then failed_check() end
end
poke2(0x4301,-123)
check(%0x4301==-123 and 13%5==3)
poke4(0x4303,-2.5)
check($0x4303==-2.5 and @(0x4303+1)==128)
check(1|2^^3&1==3)
check(1<<1+2==8 and 16>>1>>2==2)
check(0xffff==-1 and 0b0.1==0.5)
check(~0==-0x0.0001 and ~0xffff.ffff==0)
check(1>>1==0.5 and -1>>1==-0.5 and -1>>>1==32767.5)
check(1<<15==-32768 and 1<<16==0 and 1<<-1==0.5)
check(0x8000<<>1==0x0.0001 and 0x0.0001>><1==-32768)
check(1<<>32==1 and 0xffff>>32==-0x0.0001)
check(band(7,3)==3 and bor(4,2)==6 and bxor(7,3)==4)
check(bnot(0)==-0x0.0001 and shl(2,2)==8 and shr(1,1)==0.5)
check(lshr(-2,1)==32767 and rotl(1,16)==0x0.0001 and rotr(1,16)==0x0.0001)
check(band("x",3)==0 and bor(nil,2)==2)
local calls=0
local function key() calls+=1 return 1 end
local t={7}
t[key()] &= 3
t[1] |= 4
t[1] ^^= 2
check(t[1]==5 and calls==1)
local x=1
x<<=3
x>>=1
x>>>=1
x<<>=2
x>><=1
check(x==4)
cls()
if (x!=0) ?"!",5,6,12 // explicit coordinates
check(pget(6,6)==12)
cursor(2,3,8)
?"!" -- automatic newline
?"!",10
check(pget(3,3)==8 and pget(3,9)==10)
check(print("test",10,-20)==26)
cursor(0,0)
?"!\0"
?"!",7
check(pget(5,0)==7)
'''
        output = transpile(HEADER + code)
        self.assertEqual(output.count("\n"), code.count("\n")+3)
        driver = """
package.path = 'tests/reference/?.lua;runtime/?.lua;' .. package.path
local loadcart = require('pico')
local source = io.read('*a')
loadcart(source,'bits.p8')
bit = nil
loadcart(source,'fallback.p8')
assert(not pcall(loadcart,'__lua__\\nx=__p8bits.band(false,1)','bad.p8'))
"""
        result = subprocess.run([LUA, "-e", driver], input=output, text=True,
                                cwd=Path(__file__).resolve().parents[1],
                                capture_output=True, timeout=5)
        self.assertEqual(result.returncode, 0, result.stderr + output)

    def test_locations(self):
        for code in ("x +=", "x = [=[abc", "x = 'abc", "if a", "x = 1 &", "?", "?1,\n2"):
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
