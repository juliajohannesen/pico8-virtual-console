local installGraphics = not p8native and require("graphics")
local installBits = require("bits")
local installText = not p8native and require("text")
-- Host-independent PICO-8 subset. One machine and one environment per cart.
local installLibrary = require("stdlib")
local parse = require("cartridge")
local installMemory = not p8native and require("memory")

local dateFields = {"year","month","day","hour","min","sec"}
local function boot(machine, code, rom, name, audio, parameter, previousKeys)
    machine.stopped, machine.restart, machine.hz = nil, nil, 30
    local held, pressed = {}, {}
    local api = {}
    installLibrary(api)
    if machine.seed then api.srand(machine.seed) end
    if audio then
        if audio.reset then audio.reset() end
        machine.audioWrite = audio.write
        for addr,value in pairs(rom) do
            if addr>=0x3100 then audio.write(addr,value) end
        end
        api.sfx, api.music = audio.sfx, audio.music
    else
        api.sfx, api.music = function() end, function() end
    end
    if p8native then
        p8native(api,rom)
        -- Lua 5.1 limits a C function to fewer than 8000 stack entries.
        -- Return large reads through Lua so a whole video bank fits.
        local read = api.peek
        local function peek(addr,n)
            if n and n>7900 then
                return read(addr),read(addr+1),read(addr+2),read(addr+3),
                       read(addr+4),read(addr+5),read(addr+6),read(addr+7),
                       peek(addr+8,math.min(n,8192)-8)
            end
            return read(addr,n)
        end
        api.peek = peek
    else
        installMemory(api,machine,rom)
        installGraphics(api,machine)
        installText(api,machine)
    end
    machine.peek = api.peek
    local ticks = 0


    local function button(state,b)
        if b then return state[b] or false end
        local mask = 0
        for i=0,5 do if state[i] then mask = mask + 2^i end end
        return mask
    end
    function api.btn(b) return button(held,b) end
    function api.btnp(b) return button(pressed,b) end

    installBits(api)
    function api.reset()
        api.memset(0x5f00,0,128)
        api.poke(0x5f55,0x60,0x20,128)
        api.pal()
        api.clip()
        api.color()
        api.line()
    end
    local hz = 30
    api.time = function() return ticks/hz end
    api.t = api.time
    local clock = os and os.clock
    local started = clock and clock()
    function api.stat(id)
        if id==0 then return collectgarbage("count") end
        if id==1 and started then return (clock()-started)*hz end
        if id==4 then return "" end
        if id==6 then return parameter end
        if id==7 then return hz end
        if id>=16 and id<=26 then id=id+30 end
        if id>=46 and id<=57 then
            if id==57 then return audio and audio.stat and audio.stat(54)>=0 or false end
            if audio and audio.stat then return audio.stat(id) end
            return id<=54 and -1 or 0
        end
        if id>=80 and id<=95 and dateFields[id%10+1] and os and os.date then
            return os.date(id<90 and "!*t" or "*t")[dateFields[id%10+1]]
        end
        if id==100 then return nil end
        if id==110 then return false end
        return 0
    end

    -- Unwind the cart, even inside nested coroutines, without exposing
    -- the host's error handling or swallowing ordinary Lua errors.
    local control = {}
    function api.stop(message)
        machine.stopped = message and api.tostr(message) or "Stopped"
        error(control,0)
    end
    function api.run(param)
        machine.restart = param or ""
        error(control,0)
    end
    local function resumed(ok,...)
        if not ok and ... == control then error(control,0) end
        return ok,...
    end
    function api.coresume(co,...) return resumed(coroutine.resume(co,...)) end
    local function handler(err)
        if err==control or not machine.capture then return err end
        return machine.capture(err)
    end
    local function guarded(fn)
        local ok,err = xpcall(fn,handler)
        if not ok then
            if err~=control then error(err,0) end
            if audio then audio.music(-1); audio.sfx(-1) end
        end
    end

    local update
    guarded(function()
        local chunk = assert(loadstring(code, "@" .. name))
        setfenv(chunk, api)
        api.cls()
        chunk()
        update = api._update60 or api._update
        hz = api._update60 and 60 or 30
        machine.hz = hz
        if api._init then api._init() end
    end)
    local age = {}
    for i=0,5 do if previousKeys and previousKeys[i] then age[i]=0 end end
    local function frame(keys, skip_draw)
        started = clock and clock()
        local delay, interval = api.peek(0x5f5c,2)
        if delay==0 then delay=15 end
        if interval==0 then interval=4 end
        for i=0,5 do
            held[i] = keys[i] or false
            age[i] = held[i] and (age[i] or -1)+1 or nil
            local frames = age[i] and age[i]*30/hz
            pressed[i] = frames and (frames==0 or (delay~=255 and frames>=delay and (frames-delay)%interval==0))
        end
        ticks = ticks+1
        local profile = machine.profile
        local begin = profile and profile.clock()
        if update then update() end
        if profile then
            local now = profile.clock()
            profile.update = profile.update + now - begin
            profile.ticks = profile.ticks + 1
            if skip_draw then profile.skips = profile.skips + 1 end
            begin = now
        end
        if not skip_draw and api._draw then
            api._draw()
            if profile then
                profile.draw = profile.draw + profile.clock() - begin
                profile.draws = profile.draws + 1
            end
        end
    end
    function machine.step(keys,skip_draw)
        if machine.restart then
            boot(machine,code,rom,name,audio,machine.restart,keys)
        elseif not machine.stopped then
            guarded(function() frame(keys,skip_draw) end)
        end
    end
end

return function(text,name,audio,capture,seed)
    local code,rom = parse(text)
    local machine = {capture=capture,seed=seed}
    boot(machine,code,rom,name,audio,"")
    return machine
end
