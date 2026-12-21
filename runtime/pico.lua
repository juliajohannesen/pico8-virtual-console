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

    local function pixel(buffer, background, x, y, value, outside)
        x, y = floor(x), floor(y)
        if x < 0 or x > 127 or y < 0 or y > 127 then
            return floor(api.peek(0x5f36)/16)%2==1 and api.peek(outside) or 0
        end
        local addr = y*64 + floor(x/2) + 1
        local byte = buffer[addr] or background
        local scale = x%2 == 0 and 1 or 16
        local old = floor(byte/scale)%16
        if value then buffer[addr] = byte + (floor(value)%16-old)*scale end
        return old
    end

    function api.color(c)
        local old = api.peek(0x5f25)
        api.poke(0x5f25,c or 6)
        return old
    end
    function api.cls(c)
        api.cursor(0,0)
        machine.clear(floor(c or 0)%16 * 17)
    end
    function api.pset(x,y,c) pixel(machine.video,machine.background,x,y,c or api.peek(0x5f25),0x5f5b) end
    function api.pget(x,y) return pixel(machine.video,machine.background,x,y,nil,0x5f5b) end
    function api.sset(x,y,c) pixel(machine.gfx.bytes,machine.gfx.fill,x,y,c or api.peek(0x5f25),0x5f59) end
    function api.sget(x,y) return pixel(machine.gfx.bytes,machine.gfx.fill,x,y,nil,0x5f59) end
    function api.rectfill(x0,y0,x1,y1,c)
        if x0>x1 then x0,x1=x1,x0 end
        if y0>y1 then y0,y1=y1,y0 end
        x0,x1 = max(0,floor(x0)),min(127,floor(x1))
        if x0>x1 then return end
        local byte = floor(c or api.peek(0x5f25))%16 * 17
        local first,last = floor((x0+1)/2)+1,floor((x1+1)/2)
        for y=max(0,floor(y0)),min(127,floor(y1)) do
            if x0%2==1 then api.pset(x0,y,c) end
            if x1%2==0 then api.pset(x1,y,c) end
            for i=y*64+first,y*64+last do machine.video[i] = byte end
        end
    end
    -- A fully visible, unflipped tile reads four packed bytes per row.
    -- Merge only opaque nibbles, including when the destination is odd.
    local function tile(sx,sy,x,y)
        local src, dst = machine.gfx.bytes, machine.video
        local fill, bg = machine.gfx.fill, machine.background
        local odd = x%2==1
        local source, dest = sy*64+sx/2+1, y*64+floor(x/2)+1
        for row=0,7 do
            for i=0,3 do
                local b = src[source+i] or fill
                if b~=0 then
                    local d = dest+i
                    local low, high = b%16, floor(b/16)
                    if odd then
                        if low~=0 then dst[d] = (dst[d] or bg)%16 + low*16 end
                        if high~=0 then dst[d+1] = floor((dst[d+1] or bg)/16)*16 + high end
                    elseif low==0 then
                        dst[d] = (dst[d] or bg)%16 + b
                    elseif high==0 then
                        dst[d] = floor((dst[d] or bg)/16)*16 + b
                    else
                        dst[d] = b
                    end
                end
            end
            source, dest = source+64, dest+64
        end
    end

    function api.spr(n,x,y,w,h,fx,fy)
        n,x,y = floor(n),floor(x),floor(y)
        local width,height = floor((w or 1)*8),floor((h or 1)*8)
        local sx,sy = n%16*8,floor(n/16)*8
        if not fx and not fy and width==8 and height==8 and n>=0 and n<256
            and x>=0 and x<=120 and y>=0 and y<=120 and machine.gfx.bytes~=machine.video then
            return tile(sx,sy,x,y)
        end
        for j=0,min(height,128)-1 do
            for i=0,min(width,128)-1 do
                local c = api.sget(sx+(fx and width-1-i or i),sy+(fy and height-1-j or j))
                if c~=0 then api.pset(x+i,y+j,c) end
            end
        end
    end
    local function button(state,b)
        if b then return state[b] or false end
        local mask = 0
        for i=0,5 do if state[i] then mask = mask + 2^i end end
        return mask
    end
    function api.btn(b) return button(held,b) end
    function api.btnp(b) return button(pressed,b) end

    installBits(api)
    installText(api)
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
