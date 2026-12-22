__lua__
-- Exercises PICO-8 builtins and fixed-point behavior under native-host/z8lua.
assert(not io and not os and not debug and not require and not loadstring)
assert(not p8audio and not p8native)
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
