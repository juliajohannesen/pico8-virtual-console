package.path = "tests/reference/?.lua;runtime/?.lua;" .. package.path
local loadcart = require("pico")
local function cart(code)
    return loadcart("__lua__\n"..code, "test.p8")
end
local function byte(c, index)
    return c.video[index] or c.background
end

assert(not pcall(cart, "love.event.quit()"))
assert(not pcall(cart, "x=1\n__unknown__"))
assert(not pcall(cart, "x=1\n__gfx__\n123"))
assert(not pcall(cart, "\27Lua"))
local isolated = cart([[
    if io or os or love or require or debug or loadstring then fail() end
    function _init() cls(3) end
    function _update60() poke(0x6000,peek(0x6000)+1) end
    function _draw() pset(1,0,pget(0,0)+2) end
]])
assert(isolated.hz==60 and byte(isolated,1)==0x33)
isolated.step({})
assert(byte(isolated,1)==0x64)
isolated.step({},true)
assert(byte(isolated,1)==0x65)

local gfx = cart([[
    cls(1)
    spr(0,0,0)
    sset(1,0,7)
    poke(0x6001,peek(0))
    rectfill(4,0,3,0,9)
    rectfill(-4,127,0,128,5)
    pset(128,0,7)
    poke(0x7fff,0xfa)
    pset(126,127,2)
__gfx__
]].."30"..string.rep("0",126))
assert(byte(gfx,1)==0x13 and byte(gfx,2)==0x93 and byte(gfx,3)==0x19)
assert(byte(gfx,65)==0x11 and byte(gfx,8129)==0x15 and byte(gfx,8192)==0xf2)

local input = cart([[
    function _update()
        poke(0x6000,btn())
        poke(0x6001,btnp())
    end
]])
assert(input.hz==30)
for frame=0,20 do
    input.step({[0]=true,[5]=true})
    assert(byte(input,1)==33)
    assert(byte(input,2)==((frame==0 or frame==15 or frame==19) and 33 or 0))
end
input.step({})
assert(byte(input,1)==0 and byte(input,2)==0)

local file = assert(io.open(arg[1]))
local game = loadcart(file:read("*a"),"starfall.p8")
file:close()
for i=1,105 do game.step({}) end
assert(byte(game,5*64+8)==0xaa, "first star should be caught")
game.step({[4]=true})
assert(byte(game,5*64+8)==0xdd, "restart should clear score")

-- Follow each falling star using only pixels and controller input.
local function pixel(x, y)
    local pair = byte(game, y*64 + math.floor(x/2) + 1)
    return math.floor(pair / (x%2 == 0 and 1 or 16))%16
end
local won = false
for tick=1,1000 do
    local ship, target
    for i, value in pairs(game.video) do
        local y = math.floor((i-1)/64)
        for x=(i-1)%64*2,(i-1)%64*2+1 do
            if y==110 and pixel(x,y)==7 then ship = math.min(ship or 128,x) end
            if y>8 and pixel(x,y)==10 then target = math.min(target or 128,x) end
        end
    end
    assert(ship)
    local delta = target and target-ship+3 or 0
    game.step({[0]=delta < -1, [1]=delta > 1})
    if pixel(104,5)==10 then won=true; break end
end
assert(won, "could not collect all eight stars")
