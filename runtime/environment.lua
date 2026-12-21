-- Trusted helpers for operations that manipulate Lua values and coroutines.
-- Only the API table becomes the cartridge environment.
local dir,name,source,parameter,api,seed = ...
local diagnostics = assert(loadfile(dir.."/diagnostics.lua"))()
local stdlib = assert(loadfile(dir.."/stdlib.lua"))()
stdlib(api)
if seed then api.srand(seed) end
local control = {hz=30,started=os.clock()}
local audioStat = api.audioStat
api.audioStat = nil

-- Avoid exceeding a single C call's result stack limit.
local read = api.peek
local function peek(addr,n)
    if n and n>7900 then
        n = n>8192 and 8192 or n
        return read(addr),read(addr+1),read(addr+2),read(addr+3),
               read(addr+4),read(addr+5),read(addr+6),read(addr+7),
               peek(addr+8,n-8)
    end
    return read(addr,n)
end
api.peek = peek
function api.reset()
    api.memset(0x5f00,0,128)
    api.poke(0x5f55,0x60,0x20,128)
    api.pal()
    api.clip()
    api.color()
    api.line()
end

local dates = {"year","month","day","hour","min","sec"}
function api.stat(id)
    if id==0 then return collectgarbage("count") end
    if id==1 then return (os.clock()-control.started)*control.hz end
    if id==4 then return "" end
    if id==6 then return parameter end
    if id==7 then return control.hz end
    if id>=16 and id<=26 then id=id+30 end
    if id==57 then return audioStat(54)>=0 end
    if id>=46 and id<=56 then return audioStat(id) end
    if id>=80 and id<=95 and dates[id%10+1] then
        return os.date(id<90 and "!*t" or "*t")[dates[id%10+1]]
    end
    if id==100 then return nil end
    if id==110 then return false end
    return 0
end

function api.stop(message)
    control.stopped = message and api.tostr(message) or "Stopped"
    error(control,0)
end
function api.run(param)
    control.restart = param or ""
    error(control,0)
end
local function resumed(ok,...)
    if not ok and ...==control then error(control,0) end
    return ok,...
end
function api.coresume(co,...) return resumed(coroutine.resume(co,...)) end
local function handler(err)
    if err==control then return control end
    return table.concat(diagnostics.format(diagnostics.capture(err),name,source),"\n")
end
return handler,control,api
