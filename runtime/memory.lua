-- Physical RAM is eight 8 KiB banks. The sprite and screen windows can
-- alias any supported video bank without copying its contents.
local floor, min, max = math.floor, math.min, math.max
local unpack = unpack or table.unpack
local function bank()
    return {bytes={}, fill=0}
end

return function(api, machine, rom)
    local banks = {}
    for i=0,7 do banks[i] = bank() end
    for addr,value in pairs(rom) do banks[floor(addr/8192)].bytes[addr%8192+1] = value end
    local registers = banks[2].bytes
    local function reg(addr) return registers[addr-0x4000+1] or 0 end
    local function setreg(addr,value) registers[addr-0x4000+1] = value end
    local gfx, screen
    local function publish()
        machine.video, machine.background = screen.bytes, screen.fill
        machine.gfx = gfx
    end
    local function remap()
        local map = reg(0x5f56)
        local function window(addr, default)
            local page = reg(addr)
            if page~=0 and page~=0x60 and not (page>=0x80 and page%32==0 and
                (map<0x80 or page+32<=map)) then
                page = default
                setreg(addr,page)
            end
            return banks[page/32]
        end
        gfx, screen = window(0x5f54,0), window(0x5f55,0x60)
        publish()
    end
    setreg(0x5f55,0x60)
    setreg(0x5f56,0x20)
    setreg(0x5f57,128)
    setreg(0x5f25,6)
    remap()

    function machine.clear(byte)
        screen.bytes, screen.fill = {}, byte
        publish()
    end

    local function resolve(addr)
        if addr<0x2000 then return gfx end
        if addr>=0x6000 and addr<0x8000 then return screen end
        return banks[floor(addr/8192)]
    end
    local function read(addr)
        addr = addr%65536
        local b = resolve(addr)
        return b.bytes[addr%8192+1] or b.fill
    end
    local function write(addr, value)
        addr = addr%65536
        resolve(addr).bytes[addr%8192+1] = floor(value)%256
        if machine.audioWrite and ((addr>=0x3100 and addr<0x4300) or (addr>=0x5f40 and addr<=0x5f43)) then
            machine.audioWrite(addr,floor(value)%256)
        end
        if addr>=0x5f00 and addr<0x5f40 and machine.drawWrite then
            machine.drawWrite(addr, reg(addr))
        end
        if addr>=0x5f54 and addr<=0x5f56 then remap() end
    end
    function api.peek(addr, count)
        addr = floor(addr)
        if not count or count==1 then return read(addr) end
        count = min(8192,floor(count))
        -- Lua 5.1 limits the C unpack function to fewer than 8000 results.
        -- Return the excess directly from Lua for full 8 KiB transfers.
        if count>7900 then
            return read(addr),read(addr+1),read(addr+2),read(addr+3),
                   read(addr+4),read(addr+5),read(addr+6),read(addr+7),
                   api.peek(addr+8,count-8)
        end
        local values = {}
        for i=1,count do values[i] = read(addr+i-1) end
        return unpack(values)
    end
    function api.poke(addr, value, ...)
        addr = floor(addr)
        write(addr,value)
        if select("#",...)>0 then
            local rest = {...}
            for i=1,min(#rest,8191) do write(addr+i,rest[i]) end
        end
    end
    function api.peek2(addr)
        addr = floor(addr)
        local n = read(addr) + read(addr+1)*256
        return n>=32768 and n-65536 or n
    end
    function api.poke2(addr, value)
        addr = floor(addr)
        write(addr,value)
        write(addr+1,value/256)
    end
    function api.peek4(addr)
        addr = floor(addr)
        return api.peek2(addr+2) + (read(addr)+read(addr+1)*256)/65536
    end
    function api.poke4(addr, value)
        addr = floor(addr)
        api.poke2(addr,value*65536)
        api.poke2(addr+2,value)
    end
    local function length(n) return min(65536,max(0,floor(n))) end
    function api.memset(dest,value,n)
        dest,n = floor(dest)%65536,length(n)
        if dest==0x6000 and n==8192 then
            machine.clear(floor(value)%256)
            return
        end
        for i=0,n-1 do write(dest+i,value) end
    end
    function api.memcpy(dest,src,n)
        dest,src,n = floor(dest),floor(src),length(n)
        -- Snapshot first: even disjoint addresses may refer to the same bank.
        local copy = {}
        for i=1,n do copy[i] = read(src+i-1) end
        for i=1,n do write(dest+i-1,copy[i]) end
    end
    function api.reload(dest,src,n,filename)
        assert(not filename,"external cartridge reload is unsupported")
        dest,src = floor(dest or 0),floor(src or 0)%65536
        for i=0,min(length(n or 0x4300),0x4300-src)-1 do
            write(dest+i,rom[src+i] or 0)
        end
    end

    function api.fget(n, flag)
        local flags = read(0x3000+floor(n)%256)
        if flag==nil then return flags end
        return floor(flags/2^(floor(flag)%8))%2==1
    end
    function api.fset(n, flag, value)
        local addr = 0x3000+floor(n)%256
        if value==nil then write(addr,flag); return end
        local bit = 2^(floor(flag)%8)
        local flags = read(addr)
        write(addr,flags + ((value and 1 or 0)-floor(flags/bit)%2)*bit)
    end

    local function layout()
        local base, width = reg(0x5f56)*256, reg(0x5f57)
        if width==0 then width=256 end
        local limit = base>=0x8000 and 65536 or (base<0x2000 and 0x3000 or 0x4000)
        if base<0x1000 or (base>=0x3000 and base<0x8000) then return base,width,0 end
        return base,width,floor((limit-base)/width)
    end
    local function cell(x,y)
        local base,width,height = layout()
        x,y = floor(x),floor(y)
        if x<0 or x>=width or y<0 or y>=height then return end
        local addr = base+y*width+x
        if addr>=0x3000 and addr<0x4000 then addr=addr-0x2000 end
        return addr
    end
    function api.mget(x,y)
        local addr = cell(x,y)
        if addr then return read(addr) end
        return floor(reg(0x5f36)/16)%2==1 and reg(0x5f5a) or 0
    end
    function api.mset(x,y,value)
        local addr = cell(x,y)
        if addr then write(addr,value) end
    end
    function api.map(tx,ty,sx,sy,w,h,layers)
        local _,width,height = layout()
        tx,ty,sx,sy = floor(tx or 0),floor(ty or 0),floor(sx or 0),floor(sy or 0)
        local drawZero = floor(reg(0x5f36)/8)%2==1
        local ox,oy = sx-api.peek2(0x5f28),sy-api.peek2(0x5f2a)
        -- Cull whole tiles before entering the per-pixel sprite renderer.
        for j=max(0,floor(-oy/8),-ty),min(floor(h or height)-1,floor((127-oy)/8),height-ty-1) do
            for i=max(0,floor(-ox/8),-tx),min(floor(w or width)-1,floor((127-ox)/8),width-tx-1) do
                local n = api.mget(tx+i,ty+j)
                if (n~=0 or drawZero) and (not layers or layers==0 or api.band(api.fget(n),layers)~=0) then
                    api.spr(n,sx+i*8,sy+j*8)
                end
            end
        end
    end
end
