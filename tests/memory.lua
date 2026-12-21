package.path = "tests/reference/?.lua;runtime/?.lua;" .. package.path
local parse = require("cartridge")
local installMemory = require("memory")
local loadcart = require("pico")

local cart = table.concat({
    "__lua__", "cls()", "__gfx__", "ab"..string.rep("0",126),
    "__map__", "09"..string.rep("0",254),
    "__gff__", "80"..string.rep("0",254),
    "__music__", "05 01020304",
    "__sfx__", "01020304".."2af73"..string.rep("0",155),
}, "\r\n")
local _,rom = parse(cart)
assert(rom[0]==0xba and rom[0x2000]==9 and rom[0x3000]==128)
assert(rom[0x3100]==129 and rom[0x3101]==2 and rom[0x3102]==131 and rom[0x3103]==4)
assert(rom[0x3200]==0xea and rom[0x3201]==0xbf and rom[0x3240]==1 and rom[0x3243]==4)
for _,section in ipairs({"gfx","map","gff","music","sfx"}) do
    assert(not pcall(parse,"__lua__\nx=1\n__"..section.."__\n!"))
end

local m, host = {}, {}
installMemory(m,host,rom)
m.poke(0x4300,1,2,3,4)
local a,b,c,d = m.peek(0x4300,4)
assert(a==1 and b==2 and c==3 and d==4)
m.memcpy(0x4301,0x4300,3)
assert(m.peek2(0x4300)==0x0101 and m.peek2(0x4302)==0x0302)
m.memcpy(0x4300,0x4301,3)
assert(m.peek2(0x4300)==0x0201 and m.peek(0x4302)==3)
m.memset(0x4300,-1,4)
assert(m.peek4(0x4300)==-1/65536)
m.poke2(0x7fff,-32768)
assert(m.peek2(0x7fff)==-32768 and m.peek(-32768)==128)
m.poke4(-1,-1.5)
assert(m.peek(0xffff)==0 and m.peek(0)==128 and m.peek2(1)==-2 and m.peek4(-1)==-1.5)
m.poke(0x42ff,9,10)
m.reload()
assert(m.peek(0)==0xba and m.peek(1)==0 and m.peek(0x42ff)==0 and m.peek(0x4300)==10)
m.reload(0x4301,0x42ff,2)
assert(m.peek(0x4301)==0 and m.peek(0x4302)==255)
assert(not pcall(m.reload,0,0,1,"other.p8"))

assert(m.mget(0,0)==9 and m.fget(0,7))
m.fset(0,7,false)
m.fset(0,1,true)
assert(m.peek(0x3000)==2 and m.fget(0)==2)
m.fset(255,0x81)
assert(m.peek(0x30ff)==129)
m.mset(127,63,99)
m.mset(128,63,111)
assert(m.peek(0x1fff)==99 and m.mget(128,63)==0)
m.poke(0x5f57,0)
assert(m.mget(255,31)==99)
m.poke(0x5f56,0x80)
m.mset(255,127,88)
assert(m.peek(-1)==88 and m.mget(255,128)==0)
m.poke(0x5f56,0x20)
m.poke(0x5f54,0x80,0x80)
m.poke(0,0xcd)
assert(m.peek(0x8000)==0xcd and m.peek(0x6000)==0xcd and host.video[1]==0xcd)
m.poke(0x5f56,0x80)
assert(m.peek(0x5f54)==0 and m.peek(0x5f55)==0x60 and m.mget(0,0)==0xcd)
m.memset(0x6000,0x23,8192)
assert(host.background==0x23 and m.peek(0x7fff)==0x23)
m.poke(0x5f54,0x60)
m.poke(0,1,2,3,4)
m.memcpy(0x6001,0,3)
assert(m.peek2(2)==0x0302)

-- Exercise shared storage through the public cart API, including rendering.
local sample = loadcart([[
__lua__
local function check(ok)
 if not ok then failed_check() end
end
mset(0,32,0x43)
check(sget(0,64)==3 and sget(1,64)==4)
sset(1,64,6)
check(mget(0,32)==0x63)
sset(8,0,9)
mset(1,0,1)
fset(1,2)
map(0,0,-3,0,2,1,1)
check(pget(5,0)==0)
map(0,0,-3,0,2,1,2)
check(pget(5,0)==9)
poke(0x5f55,0)
cls(7)
check(sget(0,0)==7)
pset(1,0,8)
check(peek(0)==0x87 and peek(0x6000)==0x87)
poke(0x5f55,0x60)
check(pget(5,0)==9)
poke(0x5f25,11,10,12)
print("!")
check(pget(11,12)==11 and peek(0x5f27)==18)
]], "memory.p8")
assert(sample.video[3]==0x90)

-- Full-bank varargs exceed Lua 5.1's C stack limit for a single unpack.
local bulk = {}
installMemory(bulk,{}, {})
bulk.poke(0,17)
bulk.poke(8191,42)
bulk.poke(0x6000,bulk.peek(0,8192))
assert(bulk.peek(0x6000)==17 and bulk.peek(0x7fff)==42)

-- Compare odd and even tile destinations, including transparent nibbles.
loadcart([[
__lua__
poke(4,0x50,0x06,0x78,0)
for x=0,1 do
 cls(3)
 spr(1,x,0)
 if pget(x,0)~=3 or pget(x+1,0)~=5 or pget(x+2,0)~=6 or pget(x+3,0)~=3
    or pget(x+4,0)~=8 or pget(x+5,0)~=7 or pget(x+6,0)~=3 then failed_check() end
end
]], "tiles.p8")

local buttons = loadcart([[
__lua__
poke(0x5f5c,2,3)
function _update()
 if btnp(0) then poke(0x6000,peek(0x6000)+1) end
end
]], "buttons.p8")
for i=0,6 do buttons.step({[0]=true}) end
assert(buttons.video[1]==3)
