-- Text cart data becomes a read-only source for reload(). Addresses are
-- zero-based. In __gfx__ the left pixel is the low nibble, unlike __map__.
local floor = math.floor
local function hex(line, i)
    return tonumber(string.sub(line,i,i+1),16)
end

local function music(rom, row, line)
    local flags = hex(line,1)
    for channel=0,3 do
        local id = hex(line,4+2*channel)
        rom[0x3100+row*4+channel] = id%128 + floor(flags/2^channel)%2*128
    end
end

local function sfx(rom, row, line)
    local base = 0x3200 + row*68
    for i=0,3 do rom[base+64+i] = hex(line,1+2*i) end
    for note=0,31 do
        local i = 9+note*5
        local pitch = hex(line,i)
        local wave = tonumber(string.sub(line,i+2,i+2),16)
        local volume = tonumber(string.sub(line,i+3,i+3),16)
        local effect = tonumber(string.sub(line,i+4,i+4),16)
        rom[base+2*note] = pitch%64 + wave%4*64
        rom[base+2*note+1] = floor(wave/4)%2 + volume%8*2 + effect%8*16 + floor(wave/8)*128
    end
end

local sections = {
    gfx={base=0, width=128, rows=128},
    map={base=0x2000, width=256, rows=32},
    gff={base=0x3000, width=256, rows=2},
    music={width=11, rows=64, decode=music},
    sfx={width=168, rows=64, decode=sfx},
}

return function(text)
    local lines, rom, seen = {}, {}, {}
    -- Omitted music rows must be silent, not four copies of sound 0.
    for i=0,255 do rom[0x3100+i] = 0x41+i%4 end
    local section, row
    for line in string.gmatch(string.gsub(text,"\r\n","\n") .. "\n","([^\n]*)\n") do
        local tag = string.match(line,"^__([%w_]+)__$")
        if tag then
            assert(tag=="lua" or tag=="label" or sections[tag], "unsupported cart section: "..tag)
            assert(not seen[tag], "duplicate cart section: "..tag)
            seen[tag], section, row = true, tag, 0
        end
        lines[#lines+1] = section=="lua" and not tag and line or ""
        local spec = sections[section]
        if spec and not tag and line~="" then
            local pattern = section=="music" and "^%x%x %x+$" or "^%x+$"
            assert(row<spec.rows and #line==spec.width and string.match(line,pattern),
                   "invalid "..section.." row at line "..#lines)
            if spec.decode then
                spec.decode(rom,row,line)
            else
                local addr = spec.base + row*spec.width/2
                for i=1,#line,2 do
                    local b = hex(line,i)
                    if section=="gfx" then b = b%16*16 + floor(b/16) end
                    if b~=0 then rom[addr] = b end
                    addr = addr+1
                end
            end
            row = row+1
        end
    end
    local code = table.concat(lines,"\n")
    assert(string.find(code,"%S"), "missing __lua__ code")
    return code, rom
end
