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

-- Symbols are ordinary variables that carts may reassign.
for char,value in pairs({
    [0x8b]=0, [0x91]=1, [0x94]=2, [0x83]=3, [0x8e]=4, [0x97]=5, -- buttons
    -- Fill patterns; the added .5 makes the unset pixels transparent.
    [0x80]=0,      [0x81]=0x5a5a, [0x82]=0x511f, [0x84]=0x7d7d, [0x85]=0xb81d,
    [0x86]=0xf99f, [0x87]=0x51bf, [0x88]=0xb5bf, [0x89]=0x999f, [0x8a]=0xb11f,
    [0x8c]=0xa0e0, [0x8d]=0x9b3f, [0x8f]=0xb1bf, [0x90]=0xf5ff, [0x92]=0xb15f,
    [0x93]=0x1b1f, [0x95]=0xf5bf, [0x96]=0x7adf, [0x98]=0x0f0f, [0x99]=0x5555,
}) do
    if value>5 or value<0 then value=value+.5 end -- 0x8000 and up are negative
    api[string.char(char)] = value
end

local dates = {"year","month","day","hour","min","sec"}
function api.stat(id)
    if id==0 then return collectgarbage("count") end
    if id==1 then return (os.clock()-control.started)*control.hz end
    if id==4 then return "" end
    if id==6 then return parameter end
    if id==7 then return control.hz end
    if id>=16 and id<=26 then id=id+30 end
    if id==30 then return false end
    if id==31 then return "" end
    if id==57 then return audioStat(54)>=0 end
    if id>=46 and id<=56 then return audioStat(id) end
    if id>=80 and id<=95 and dates[id%10+1] then
        return os.date(id<90 and "!*t" or "*t")[dates[id%10+1]]
    end
    if id==100 then return nil end
    if id==110 then return false end
    return 0
end

-- Accepted but ignored. The cart is read-only and is the only one installed,
-- the console has no GPIO pins, and the pause menu has no custom entries.
local function ignore() end
for _,stub in ipairs({"menuitem","cstore","load","serial"}) do api[stub]=ignore end

api.mapdraw = api.map
function api.inext(list,i)
    i = (i or 0)+1
    if list[i]~=nil then return i,list[i] end
end

function api.stop(message)
    control.stopped = message and api.tostr(message) or "Stopped"
    error(control,0)
end
function api.run(param)
    control.restart = param or ""
    error(control,0)
end
local request = api.request
api.request = nil
-- The remaining commands record videos or manage files on a desktop.
function api.extcmd(command)
    if command=="reset" then api.run() end
    if command=="pause" then request(false) end
    if command=="shutdown" then request(true) end
end

-- All cart code runs in one coroutine, so flip() can suspend it anywhere and
-- let the console finish the frame.
local frame = {}
function api.flip() coroutine.yield(frame) end
local function resumed(co,ok,...)
    if ok and ...==frame then
        -- The cart called flip() in its own coroutine: suspend that as well.
        coroutine.yield(frame)
        return resumed(co,coroutine.resume(co))
    end
    if not ok and ...==control then error(control,0) end
    return ok,...
end
function api.coresume(co,...) return resumed(co,coroutine.resume(co,...)) end
local function handler(err)
    if err==control then return control end
    return table.concat(diagnostics.format(diagnostics.capture(err),name,source),"\n")
end

local worker = coroutine.create(function(fn)
    while true do fn = coroutine.yield(xpcall(fn,handler)) end
end)
-- Call fn, or continue it after a flip. Returns true once it has finished.
function control.run(fn)
    local _,ok,err = coroutine.resume(worker,fn)
    if ok==frame then return false end
    if ok==true and coroutine.status(worker)=="suspended" then return true end
    if ok==false then error(err,0) end
    error("attempt to yield from outside a coroutine",0)
end
return handler,control,api
