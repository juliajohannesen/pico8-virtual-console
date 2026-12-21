package.path = "tests/reference/?.lua;runtime/?.lua;" .. package.path
local file = assert(io.open(arg[1]))
local source = file:read("*a")
file:close()

local bytes, sounds, patterns = {}, {}, {}
local audio = {
    write = function(addr,v) bytes[addr] = v end,
    sfx = function(...) sounds[#sounds+1] = {...} end,
    music = function(...) patterns[#patterns+1] = {...} end,
}
local loadcart = require("pico")
local cart = loadcart(source,"audio.p8",audio)
assert(sounds[1][1]==0)
cart.step({[1]=true})
cart.step({[5]=true})
assert(sounds[2][1]==1 and sounds[2][2]==3)
cart.step({[4]=true})
assert(patterns[1][1]==0 and patterns[1][3]==3)
cart.step({[3]=true})
assert(patterns[2][1]==-1 and sounds[3][1]==-1)
assert(bytes[0x3104]==65 and bytes[0x3107]==68)
assert(bytes[0x3100]==136 and bytes[0x3101]==137)
assert(bytes[0x3200]==24 and bytes[0x3241]==12)
if arg[2] then
    local out = assert(io.open(arg[2],"wb"))
    for i=0x3100,0x42ff do out:write(string.char(bytes[i] or 0)) end
    out:close()
end
loadcart([[
__lua__
poke(0x3200,31,4)
poke(0x3100,8)
reload(0x3200,0x3200,1)
]],"write.p8",audio)
assert(bytes[0x3100]==8 and bytes[0x3200]==0 and bytes[0x3201]==4)
loadcart([[
__lua__
poke(0x5f40,1,2,3,4)
]],"hardware.p8",audio)
for i=0,3 do assert(bytes[0x5f40+i]==i+1) end
loadcart([[
__lua__
poke(0x5f40,1,2,3,4)
reset()
]],"reset.p8",audio)
for i=0,3 do assert(bytes[0x5f40+i]==0) end
