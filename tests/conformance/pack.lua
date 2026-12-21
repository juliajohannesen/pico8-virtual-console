local input = assert(io.open(arg[1],"rb"))
local _,ram = require("runtime.cartridge")(input:read("*a"))
input:close()
local output = assert(io.open(arg[2],"wb"))
for addr=0x3100,0x42ff do output:write(string.char(ram[addr] or 0)) end
assert(output:close())
