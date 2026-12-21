-- Run from the project root with a translated text cartridge.
-- stdout is deterministic. CPU timings go to stderr and exclude hashing.
package.path = "tests/reference/?.lua;runtime/?.lua;"..package.path
local file = assert(io.open((assert(arg[1], "expected translated .p8"))))
local cart = require("pico")(file:read("*a"),"game.p8",nil,nil,1)
file:close()
local p = {clock=os.clock, ticks=0,draws=0,skips=0,update=0,draw=0}
cart.profile = p
local samples = {}
local function checksum(base,size)
    -- Adler-32 over the logical memory window.
    local a,b = 1,0
    for i=base,base+size-1 do
        a = (a+cart.peek(i))%65521
        b = (b+a)%65521
    end
    return string.format("%04x%04x",b,a)
end
print("tick,ram,screen,palette")
for tick=1,tonumber(arg[2]) or 300 do
    -- Start on O, then move right and periodically jump and dash.
    local keys = {[1]=tick>=120, [4]=tick==30 or (tick>=120 and tick%40<4),
                  [5]=tick>=120 and tick%40==10}
    local start = os.clock()
    cart.step(keys,false)
    samples[tick] = os.clock()-start
    if tick%30==0 or tick==1 then
        print(table.concat({tick,checksum(0,65536),checksum(0x6000,8192),checksum(0x5f10,16)},","))
    end
end
table.sort(samples)
io.stderr:write(string.format("host CPU ms   update %.3f   draw %.3f   step p95 %.3f\n",
    p.update*1000/math.max(1,p.ticks),p.draw*1000/math.max(1,p.draws),
    samples[math.ceil(#samples*.95)]*1000))
