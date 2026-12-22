__lua__
-- Exercises PICO-8 builtins and fixed-point behavior under native-host/z8lua.
assert(not io and not os and not debug and not require and not loadstring)
assert(not p8audio and not p8native)
for value in all(nil) do assert(false) end
foreach(nil,function() assert(false) end)
assert(band(7,3)==3 and bxor(5,6)==3 and bnot(0)==0xffff.ffff)
assert(shr(-2,1)==-1 and lshr(-2,1)==32767)
assert(rotl(-32768,1)==0x0.0001 and rotr(0x0.0001,1)==-32768)
assert(sin(.25)==-1 and cos(.5)==-1 and atan2(0,1)==.75)
assert(mid(9,2,3)==3 and flr(-.1)==-1 and sqrt(-1)==0)
srand(77)
local first=rnd(100)
srand(77)
assert(first==rnd(100) and rnd({42})==42 and rnd({})==nil)

poke4(-1,-1.5)
assert(peek4(65535)==-1.5 and peek(0)==128)
poke(0,17)
poke(8191,42)
poke(0x6000,peek(0,8192))
assert(peek(0x6000)==17 and peek(0x7fff)==42)
poke(0x5f54,0x80,0x80)
poke(0,1,2,3,4)
memcpy(0x6001,0,3)
assert(peek2(0x8002)==0x0302 and peek2(2)==0x0302)
poke(0x5f56,0x80)
assert(peek(0x5f54)==0 and peek(0x5f55)==0x60 and mget(0,0)==1)
reset()
mset(0,32,0x43)
assert(sget(0,64)==3 and sget(1,64)==4)
cls(1)
poke(4,0x32,4)
pal(3,10)
palt(2,true)
sspr(8,0,4,1,0,0,8,2,true)
assert(pget(0,0)==1 and pget(2,1)==4 and pget(4,0)==10 and pget(7,0)==1)
pal()
clip(2,2,6,6)
fillp(0x8001)
rectfill(-10,-10,12,12,0x23)
assert(pget(1,2)==1 and pget(3,3)==2 and pget(4,3)==3 and pget(8,2)==1)
reset()
cls()
print("!",7,8,10)
assert(pget(8,8)==10)
sfx(0,2)
assert(stat(48)==0 and stat(18)==0)
sfx(-1)
assert(stat(48)==-1)

-- Symbols are single characters, and variables holding buttons or patterns.
assert(⬅️==0 and ➡️==1 and ⬆️==2 and ⬇️==3 and 🅾️==4 and ❎==5)
assert(#"❎⬅️"==2 and ord("❎")==151 and ord("◝")==255 and "あ"==chr(154))
assert(btn(❎)==false and btnp(⬅️)==false and btn(0,1)==false and btn()==0)
assert(█==0 and ▒==0x5a5a.8 and ●==0xf99f.8 and ▥==0x5555.8)

-- Unsupported features are ignored instead of stopping the cart.
menuitem(1,"restart",function() assert(false) end)
menuitem(1)
poke(0,1)
cstore() cstore(0,0,16,"save.p8")
reload(0,0,16,"save.p8")
assert(peek(0)==1)
reload(0,0,1)
assert(peek(0)==0)
load("other.p8","back","x")
serial(0x804,0x4300,1)
assert(stat(30)==false and stat(31)=="")
mapdraw(0,0,0,0,1,1)
for i,v in inext,{7,8} do assert(v==i+6) end

-- Textured lines sample map tiles. Tile 1 has colour x+1 in column x, and
-- tile 2 has colour y+8 in row y.
reset() cls()
memset(0,0,0x3100)
for y=0,7 do for x=0,7 do sset(8+x,y,x+1) sset(16+x,y,y+8) end end
mset(4,3,1) mset(5,3,2) mset(6,3,1) fset(2,2)
tline(10,20,33,20,4,3)
for x=0,7 do
 assert(pget(10+x,20)==x+1 and pget(26+x,20)==x+1 and pget(18+x,20)==8)
end
assert(pget(9,20)==0 and pget(34,20)==0)
-- Reversed, vertical and diagonal lines start from their first point.
tline(7,40,0,40,4,3)
tline(50,0,50,7,5,3,0,.125)
tline(7,57,0,50,4,3)
for i=0,7 do
 assert(pget(7-i,40)==i+1 and pget(50,i)==i+8 and pget(7-i,57-i)==i+1)
end
-- Off-screen starts, camera, clipping, layers, transparency and palettes.
camera(1,1) clip(0,0,6,128)
tline(-7,71,8,71,4,3)
camera() clip()
for x=0,5 do assert(pget(x,70)==8) end
assert(pget(6,70)==0)
tline(0,80,23,80,4,3,.125,0,2)
assert(pget(0,80)==0 and pget(8,80)==8 and pget(16,80)==0)
palt(1,true) pal(2,14)
tline(0,81,7,81,4,3)
assert(pget(0,81)==0 and pget(1,81)==14 and pget(2,81)==3)
pal()
-- Looping within two tiles from an offset, then pixel units.
poke(0x5f38,2,1,4,3)
tline(0,82,31,82,0,0)
assert(pget(0,82)==1 and pget(8,82)==8 and pget(16,82)==1 and pget(24,82)==8)
poke(0x5f38,0,0,0,0)
tline(16)
tline(0,83,7,83,32,24)
tline(0,84,7,84,32,24,.5,0)
assert(pget(7,83)==8 and pget(2,84)==2 and pget(7,84)==4)
tline(13)
poke(0x5f36,8)
rectfill(0,90,9,90,5) palt(0,false)
tline(0,90,7,90,0,0)
assert(pget(0,90)==0 and pget(8,90)==5)
reset()

-- Inverted shapes fill the clip region around themselves.
local shapes={
 function(c) circfill(64,60,20,c) end, function(c) ovalfill(-9,30,50,41,c) end,
 function(c) rectfill(10,10,90,40,c) end, function(c) rrectfill(20,9,40,30,8,c) end,
 function(c) circfill(-90,60,20,c) end,
}
for shape in all(shapes) do
 cls() clip(4,5,100,90)
 shape(7)
 local before={}
 for i=0,16383 do before[i]=pget(i%128,i\128) end
 cls() clip(4,5,100,90)
 poke(0x5f34,2)
 shape(0x1807)
 poke(0x5f34,0)
 for i=0,16383 do
  local x,y=i%128,i\128
  local want=x>=4 and x<104 and y>=5 and y<95 and 7-before[i] or 0
  assert(pget(x,y)==want)
 end
end
cls() clip()
circfill(64,64,9,0x1807)
assert(pget(0,0)==0 and pget(64,64)==7)
-- Colours can also carry a fill pattern once enabled.
poke(0x5f34,1)
rectfill(0,0,7,7,0x114e.8000)
assert(pget(0,0)==0 and pget(1,0)==14 and peek2(0x5f31)==0x8000 and peek(0x5f33)==4)
rectfill(0,0,7,7,0x104e.8000)
assert(pget(0,0)==4)
reset()

-- P8SCII. Compare drawn regions against the same text built from pixels.
reset()
local function region(fn)
 cls() fn()
 local s=""
 for y=0,23 do for x=0,63 do s..=chr(48+pget(x,y)) end end
 return s
end
local function same(a,b)
 assert(region(type(a)=="string" and function() print(a,8,8,7) end or a)==
        region(type(b)=="string" and function() print(b,8,8,7) end or b))
end
local function at(...)
 local list={...}
 return function() for p in all(list) do print(p[1],p[2],p[3],p[4] or 7) end end
end
same("a\-gb","ab")
same("\*3a","aaa")
same("a\-ib",at({"a",8,8},{"b",14,8}))
same("a\|eb",at({"a",8,8},{"b",12,6}))
same("a\+hfb",at({"a",8,8},{"b",13,7}))
same("a\bb",at({"a",8,8},{"b",8,8}))
same("a\tb",at({"a",8,8},{"b",16,8}))
same("a\^sa\tb",at({"a",8,8},{"b",20,8}))
same("a\nb",at({"a",8,8},{"b",8,14}))
same("a\rb",at({"a",8,8},{"b",8,8}))
same("a\0b","a")
same("a\fcb",at({"a",8,8},{"b",12,8,12}))
assert(peek(0x5f25)==12)
same("a\^x6bc",at({"a",8,8},{"b",12,8},{"c",18,8}))
same("a\^y9\nb",at({"a",8,8},{"b",8,17}))
same("a\^j42b",at({"a",8,8},{"b",16,8}))
same("ab\^hc\^gd\ne",at({"abc",8,8},{"d",16,8},{"e",16,14}))
same("\^r6abcd",at({"abcd",8,8}))
same("\^r5abcd",at({"abc",8,8},{"d",8,14}))
same("e\v7'",at({"e",8,8},{"'",9,1}))
same("e\v7'x",at({"ex",8,8},{"'",9,1}))
-- Rendering modes. "-" is a three-pixel bar in the third row.
same("\^w-",function() rectfill(8,10,13,10,7) end)
same("\^t-",function() rectfill(8,12,10,13,7) end)
same("\^w\^t-\^-w\^-t-",function() rectfill(8,12,13,13,7) rectfill(16,10,18,10,7) end)
same("\^p-",function() for x=8,12,2 do pset(x,12,7) end end)
same("\#3-",function() rectfill(7,7,11,13,3) rectfill(8,10,10,10,7) end)
same("\^-b\#3-",function() rectfill(8,8,11,13,3) rectfill(8,10,10,10,7) end)
same("\^i-",function() rectfill(7,7,11,13,7) rectfill(8,10,10,10,0) end)
same("\^u ",function() rectfill(7,13,11,13,7) end)
same("\^o8ff-",function() rectfill(7,9,11,11,8) rectfill(8,10,10,10,7) end)
same("\^o85a-",function() rectfill(8,9,10,11,8) rectfill(7,10,11,10,8) rectfill(8,10,10,10,7) end)
same("\^o!ff-",function() rect(7,9,11,11,7) end)
-- Inline characters and symbols.
same("\^:0100000000000080a",function() pset(8,8,7) pset(15,15,7) print("a",16,8,7) end)
same("\^.\1\0\0\0\0\0\0\128",function() pset(8,8,7) pset(15,15,7) end)
same("█-",function() rectfill(8,8,14,12,7) rectfill(16,10,18,10,7) end)
same("\^:447cb67c3e7f0106","\^.D|\182|>\127\1\6")
assert(print("❎a",0,0)==12 and print("",5,5)==5)
print("\^@43100003abcz",0,0)
assert(peek(0x4310)==97 and peek(0x4312)==99 and peek(0x4313)==0)
print("\^!4320hey",0,0)
assert(peek2(0x4321)==0x7965)
same(function() print("junk") print("\^c1") end,function() cls(1) end)
-- Custom fonts: character "a" is one pixel, 5 wide and 9 tall.
poke(0x5600,5,9,9,1,2)
poke(0x5600+97*8,1)
same("\014aa\015-",function() pset(9,10,7) pset(14,10,7) rectfill(18,10,20,10,7) end)
poke(0x5605,1) poke(0x5600+97\2,0xa0)
same("\014aa",function() pset(9,9,7) pset(16,9,7) end)
poke(0x5f58,0x81)
same("a",function() pset(9,9,7) end)
poke(0x5f58,1|2|4) poke(0x5f59,0x05)
same("--",function() rectfill(8,10,13,10,7) rectfill(18,10,23,10,7) end)
poke(0x5f58,0,0)
memset(0x5600,0,2048)
-- Sound: a plain beep, an existing effect, and notes written to a slot.
sfx(-1)
print("\a",0,0)
assert(stat(46)==60 and peek(0x3200+60*68)==46)
print("\as4x5c1eg#-",0,0)
assert(stat(47)==61 and peek(0x3200+61*68+65)==4)
assert(peek(0x3200+61*68)&63==12 and peek(0x3202+61*68)&63==16 and peek(0x3204+61*68)&63==20)
assert(peek(0x3201+61*68)==1|5<<1|5<<4)
poke(0x3200+12*68,99)
print("\a12",0,0)
assert(stat(48)==12 and peek(0x3200+12*68)==99)
sfx(-1)
-- Printing at the bottom still scrolls by whole lines.
cls() cursor(0,122)
print("-") print("-")
assert(pget(0,118)==peek(0x5f25)&15 and pget(0,124)==pget(0,118))
reset()

-- A colour given to any drawing function stays current; sset only reads it.
for i,draw in ipairs({
 function(c) pset(0,0,c) end, function(c) line(0,0,3,3,c) end, function(c) line(5,5,c) end,
 function(c) rect(0,0,3,3,c) end, function(c) rectfill(0,0,3,3,c) end,
 function(c) circ(9,9,3,c) end, function(c) circfill(9,9,3,c) end,
 function(c) oval(0,0,3,3,c) end, function(c) ovalfill(0,0,3,3,c) end,
 function(c) rrect(0,0,9,9,2,c) end, function(c) rrectfill(0,0,9,9,2,c) end,
 function(c) print("a",0,0,c) end, function(c) print("",c) end,
}) do
 draw(0x20+i)
 assert(peek(0x5f25)==0x20+i)
 draw()
 assert(peek(0x5f25)==0x20+i)
end
sset(0,0,3) cls(4) spr(0,0,0)
assert(color(9)==0x2d and color()==9)
rectfill(20,20,30,30,12)
print("-",40,40)
assert(pget(40,42)==12)
reset()
