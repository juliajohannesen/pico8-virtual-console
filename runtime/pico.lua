local installGraphics = require("graphics")
local installBits = require("bits")
local installText = require("text")
-- Host-independent PICO-8 subset. One machine and one environment per cart.
local floor, min, max = math.floor, math.min, math.max
local parse = require("cartridge")
local installMemory = require("memory")

return function(text, name)
    local code, rom = parse(text)
    local held, pressed = {}, {}
    local machine = {}
    local api = {flr=floor, min=min, max=max, abs=math.abs, sqrt=math.sqrt}
    installMemory(api,machine,rom)
    local ticks = 0

    installGraphics(api,machine)

    local function button(state,b)
        if b then return state[b] or false end
        local mask = 0
        for i=0,5 do if state[i] then mask = mask + 2^i end end
        return mask
    end
    function api.btn(b) return button(held,b) end
    function api.btnp(b) return button(pressed,b) end

    installBits(api)
    installText(api,machine)
    local hz = 30
    api.time = function() return ticks/hz end
    api.t = api.time
    local chunk = assert(loadstring(code, "@" .. name))
    setfenv(chunk, api)
    api.cls()
    chunk()
    local update = api._update60 or api._update
    hz = api._update60 and 60 or 30
    machine.hz = hz
    if api._init then api._init() end
    local age = {}
    function machine.step(keys, skip_draw)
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
        if update then update() end
        if not skip_draw and api._draw then api._draw() end
    end
    return machine
end
