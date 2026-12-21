local installBits = require("bits")
local installText = require("text")
-- Host-independent PICO-8 subset. One machine and one environment per cart.
local floor, min, max = math.floor, math.min, math.max
local screen = 0x6000

local function parse(text, ram)
    local lines, section, row = {}, nil, 0
    for line in (text:gsub("\r\n", "\n") .. "\n"):gmatch("([^\n]*)\n") do
        local tag = line:match("^__([%w_]+)__$")
        if tag then
            assert(tag == "lua" or tag == "gfx" or tag == "label",
                   "unsupported cart section: " .. tag)
            section = tag
        end
        -- Leave blank lines for non-code sections to preserve diagnostics.
        lines[#lines+1] = section == "lua" and not tag and line or ""
        if section == "gfx" and not tag and line ~= "" then
            assert(row < 128 and #line == 128 and line:match("^%x+$"), "invalid sprite row")
            for x = 0, 63 do
                local i = 2*x + 1
                ram[row*64+x] = tonumber(line:sub(i+1,i+1)..line:sub(i,i), 16)
            end
            row = row + 1
        end
    end
    local code = table.concat(lines, "\n")
    assert(code:find("%S"), "missing __lua__ code")
    return code
end

return function(text, name)
    local ram, held, pressed = {}, {}, {}
    local video, background
    local machine = {}
    local api = {flr=floor, min=min, max=max, abs=math.abs, sqrt=math.sqrt}
    local pen, ticks = 6, 0
    local function peek(addr)
        addr = floor(addr)%65536
        if addr>=screen and addr<0x8000 then return video[addr-screen+1] or background end
        return ram[addr] or 0
    end
    local function poke(addr, value)
        addr, value = floor(addr)%65536, floor(value)%256
        if addr>=screen and addr<0x8000 then video[addr-screen+1] = value
        else ram[addr] = value end
    end
    api.peek, api.poke = peek, poke

    local function pixel(buffer, x, y, value)
        x, y = floor(x), floor(y)
        if x < 0 or x > 127 or y < 0 or y > 127 then return 0 end
        local addr = y*64 + floor(x/2) + (buffer == video and 1 or 0)
        local byte = buffer[addr] or (buffer == video and background or 0)
        local scale = x%2 == 0 and 1 or 16
        local old = floor(byte/scale)%16
        if value then buffer[addr] = byte + (floor(value)%16-old)*scale end
        return old
    end

    function api.color(c) local old = pen; pen = c or 6; return old end
    function api.cls(c)
        api.cursor(0,0)
        -- A missing screen byte represents two pixels of the last clear color.
        background = floor(c or 0)%16 * 17
        video = {}
        machine.video, machine.background = video, background
    end
    function api.pset(x,y,c) pixel(video,x,y,c or pen) end
    function api.pget(x,y) return pixel(video,x,y) end
    function api.sset(x,y,c) pixel(ram,x,y,c or pen) end
    function api.sget(x,y) return pixel(ram,x,y) end
    function api.rectfill(x0,y0,x1,y1,c)
        if x0>x1 then x0,x1=x1,x0 end
        if y0>y1 then y0,y1=y1,y0 end
        x0,x1 = max(0,floor(x0)),min(127,floor(x1))
        if x0>x1 then return end
        local byte = floor(c or pen)%16 * 17
        local first,last = floor((x0+1)/2)+1,floor((x1+1)/2)
        for y=max(0,floor(y0)),min(127,floor(y1)) do
            if x0%2==1 then api.pset(x0,y,c) end
            if x1%2==0 then api.pset(x1,y,c) end
            for i=y*64+first,y*64+last do video[i] = byte end
        end
    end
    function api.spr(n,x,y,w,h,fx,fy)
        local width,height = floor((w or 1)*8),floor((h or 1)*8)
        local sx,sy = n%16*8,floor(n/16)*8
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
    local chunk = assert(loadstring(parse(text,ram), "@" .. name))
    setfenv(chunk, api)
    api.cls()
    chunk()
    local update = api._update60 or api._update
    hz = api._update60 and 60 or 30
    machine.hz = hz
    if api._init then api._init() end
    local age = {}
    function machine.step(keys, skip_draw)
        for i=0,5 do
            held[i] = keys[i] or false
            age[i] = held[i] and (age[i] or -1)+1 or nil
            local frames = age[i] and age[i]*30/hz
            pressed[i] = frames and (frames==0 or (frames>=15 and (frames-15)%4==0))
        end
        ticks = ticks+1
        if update then update() end
        if not skip_draw and api._draw then api._draw() end
    end
    return machine
end
