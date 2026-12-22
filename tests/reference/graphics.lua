-- Coordinates enter in world space. Only screen-space pixels reach the
-- packed framebuffer. Clip bounds are exclusive on the right and bottom.
local floor, min, max, abs, sqrt = math.floor, math.min, math.max, math.abs, math.sqrt
local function clamp(x) return max(0,min(128,floor(x))) end
local function bounds(a,b) return min(a,b),max(a,b) end

return function(api,machine)
    local peek, poke = api.peek, api.poke
    local left,top,right,bottom = 0,0,128,128
    local cx,cy = 0,0
    local draw,display,secondary = {},{},{}
    local pattern,flags,pen = 0,0,6
    local plain = true
    machine.display = display

    -- Keep frequently used state local, including changes from direct pokes.
    function machine.drawWrite(addr,value)
        if addr<0x5f10 then
            draw[addr-0x5f00] = value
            plain = false
        elseif addr<0x5f20 then
            display[addr-0x5f10] = value
        elseif addr<=0x5f23 then
            left,top,right,bottom = peek(0x5f20),peek(0x5f21),clamp(peek(0x5f22)),clamp(peek(0x5f23))
        elseif addr==0x5f25 then
            pen = value
        elseif addr>=0x5f28 and addr<=0x5f2b then
            cx,cy = api.peek2(0x5f28),api.peek2(0x5f2a)
        elseif addr==0x5f31 or addr==0x5f32 then
            pattern = api.peek2(0x5f31)%65536
        elseif addr==0x5f33 then
            flags = value
        end
    end

    function api.camera(x,y)
        local ox,oy = cx,cy
        api.poke2(0x5f28,x or 0)
        api.poke2(0x5f2a,y or 0)
        return ox,oy
    end

    function api.clip(x,y,w,h,intersect)
        local l,t,r,b = left,top,right,bottom
        x,y,w,h = x or 0,y or 0,w or 128,h or 128
        local x1,y1 = clamp(x+w),clamp(y+h)
        x,y = clamp(x),clamp(y)
        if intersect then
            x,y,x1,y1 = max(x,l),max(y,t),min(x1,r),min(y1,b)
        end
        poke(0x5f20,x,y,max(x,x1),max(y,y1))
        return l,t,r-l,b-t
    end

    function api.color(c)
        local old = pen
        poke(0x5f25,c or 6)
        return old
    end

    function api.fillp(p)
        local old = pattern + flags/8
        p = p or 0
        api.poke2(0x5f31,p)
        poke(0x5f33,floor(p*8)%8)
        return old
    end

    function api.pal(a,b,p)
        if type(a)=="table" then
            for i,v in pairs(a) do api.pal(i,v,b) end
        elseif b==nil then
            for i=0,15 do
                if not a or a==0 then poke(0x5f00+i,i==0 and 16 or i) end
                if not a or a==1 then poke(0x5f10+i,i) end
                if not a or a==2 then secondary[i] = i*17 end
            end
            if not a or a==0 then plain = true end
        else
            local i = floor(a)%16
            if p==1 then
                local old = display[i]
                poke(0x5f10+i,b)
                return old
            elseif p==2 then
                local old = secondary[i]
                secondary[i] = floor(b)%256
                return old
            else
                local old = draw[i]%16
                poke(0x5f00+i,draw[i]-old+floor(b)%16)
                return old
            end
        end
    end

    function api.palt(c,t)
        if t==nil then
            local old = 0
            for i=0,15 do
                if api.palt(i,floor((c or 32768)/2^(15-i))%2==1) then old = old+2^(15-i) end
            end
            return old
        end
        local i = floor(c)%16
        local old = draw[i]>=16
        poke(0x5f00+i,draw[i]%16+(t and 16 or 0))
        return old
    end
    api.pal()

    function api.cls(c)
        api.clip()
        api.cursor(0,0)
        machine.clear(draw[floor(c or 0)%16]%16 * 17)
    end

    local function read(buffer,bg,x,y,outside)
        if x<0 or x>127 or y<0 or y>127 then
            return floor(peek(0x5f36)/16)%2==1 and peek(outside) or 0
        end
        local b = buffer[y*64+floor(x/2)+1] or bg
        return x%2==0 and b%16 or floor(b/16)
    end
    local function write(buffer,bg,x,y,c)
        local i = y*64+floor(x/2)+1
        local b = buffer[i] or bg
        if x%2==0 then buffer[i] = b-b%16+c else buffer[i] = b%16+c*16 end
    end
    function api.pget(x,y)
        return read(machine.video,machine.background,floor(x)-cx,floor(y)-cy,0x5f5b)
    end
    function api.sget(x,y)
        return read(machine.gfx.bytes,machine.gfx.fill,floor(x),floor(y),0x5f59)
    end
    function api.sset(x,y,c)
        x,y = floor(x),floor(y)
        if x>=0 and x<128 and y>=0 and y<128 then
            write(machine.gfx.bytes,machine.gfx.fill,x,y,floor(c or pen)%16)
        end
    end

    local function ink(c)
        if c then poke(0x5f25,c) end
        c = floor(c or pen)
        local lo = draw[c%16]%16
        if flags%2==1 then return secondary[lo] end
        if pattern==0 then return lo end
        return lo + draw[floor(c/16)%16]%16*16
    end
    local function dot(x,y,c)
        if x<left or x>=right or y<top or y>=bottom then return end
        if pattern~=0 and floor(pattern/2^(15-y%4*4-x%4))%2==1 then
            if flags>=4 then return end
            c = floor(c/16)
        end
        write(machine.video,machine.background,x,y,c%16)
    end
    function api.pset(x,y,c) dot(floor(x)-cx,floor(y)-cy,ink(c)) end
    -- Text uses the draw palette and clip, but ignores shape fill patterns.
    function machine.textPixel(x,y)
        x,y = floor(x)-cx,floor(y)-cy
        if x>=left and x<right and y>=top and y<bottom then
            write(machine.video,machine.background,x,y,draw[pen%16]%16)
        end
    end
    local function span(x0,x1,y,c)
        if y<top or y>=bottom then return end
        x0,x1 = max(left,x0),min(right-1,x1)
        if x0>x1 then return end
        if pattern~=0 then
            for x=x0,x1 do dot(x,y,c) end
            return
        end
        if x0%2==1 then dot(x0,y,c) end
        if x1%2==0 then dot(x1,y,c) end
        local byte = c%16*17
        for i=y*64+floor((x0+1)/2)+1,y*64+floor((x1+1)/2) do machine.video[i] = byte end
    end

    local lastX,lastY
    function api.line(x0,y0,x1,y1,c)
        if not x0 then lastX,lastY=nil,nil; return end
        if not y1 then
            c,x1,y1,x0,y0 = x1,x0,y0,lastX,lastY
        end
        lastX,lastY = x1,y1
        if not x0 then return end
        x0,y0,x1,y1 = floor(x0)-cx,floor(y0)-cy,floor(x1)-cx,floor(y1)-cy
        c = ink(c)
        if y0==y1 then span(min(x0,x1),max(x0,x1),y0,c); return end
        -- Step only along the visible part of the major axis.
        local steep = abs(y1-y0)>abs(x1-x0)
        if steep then x0,y0,x1,y1 = y0,x0,y1,x1 end
        if x0>x1 then x0,x1,y0,y1 = x1,x0,y1,y0 end
        for x=max(0,x0),min(127,x1) do
            local y = y0+floor((x-x0)*(y1-y0)/(x1-x0)+0.5)
            if steep then dot(y,x,c) else dot(x,y,c) end
        end
    end

    local function box(x0,y0,x1,y1)
        local l,r = bounds(floor(x0)-cx,floor(x1)-cx)
        local t,b = bounds(floor(y0)-cy,floor(y1)-cy)
        return l,t,r,b
    end
    function api.rectfill(x0,y0,x1,y1,c)
        local l,t,r,b = box(x0,y0,x1,y1)
        c = ink(c)
        for y=max(top,t),min(bottom-1,b) do span(l,r,y,c) end
    end
    function api.rect(x0,y0,x1,y1,c)
        local l,t,r,b = box(x0,y0,x1,y1)
        c = ink(c)
        span(l,r,t,c)
        span(l,r,b,c)
        for y=max(top,t+1),min(bottom-1,b-1) do dot(l,y,c); dot(r,y,c) end
    end

    local function rounded(x,y,w,h,r,c,filled)
        w,h = floor(w),floor(h)
        if w<=0 or h<=0 then return end
        r = max(0,min(floor(r or 0),floor(w/2),floor(h/2)))
        local l,t = floor(x)-cx,floor(y)-cy
        local rightEdge,b = l+w-1,t+h-1
        c = ink(c)
        local function inset(distance)
            local d = max(0,r-distance)
            return min(floor((w-1)/2),r-floor(sqrt(r*r-d*d)))
        end
        for row=max(top,t),min(bottom-1,b) do
            local edge = min(row-t,b-row)
            local i = inset(edge)
            if filled or edge==0 then
                span(l+i,rightEdge-i,row,c)
            else
                local j = max(i,inset(edge-1)-1)
                span(l+i,l+j,row,c)
                span(rightEdge-j,rightEdge-i,row,c)
            end
        end
    end
    function api.rrect(x,y,w,h,r,c) rounded(x,y,w,h,r,c,false) end
    function api.rrectfill(x,y,w,h,r,c) rounded(x,y,w,h,r,c,true) end

    -- Sample both axes so shallow arcs stay connected, even at half-pixel
    -- centers. Work is bounded by the screen size for large off-screen ovals.
    local function ellipse(l,t,r,b,c,filled)
        c = ink(c)
        if r<left or l>=right or b<top or t>=bottom then return end
        local mx,my,rx,ry = (l+r)/2,(t+b)/2,(r-l)/2,(b-t)/2
        if ry==0 then span(l,r,t,c); return end
        for y=max(top,t),min(bottom-1,b) do
            local offset = floor(mx + rx*sqrt(max(0,1-((y-my)/ry)^2)) + 0.5)
            local start = l+r-offset
            if filled then span(start,offset,y,c) else dot(start,y,c); dot(offset,y,c) end
        end
        if rx==0 then return end
        for x=max(left,l),min(right-1,r) do
            local offset = floor(my + ry*sqrt(max(0,1-((x-mx)/rx)^2)) + 0.5)
            dot(x,t+b-offset,c)
            dot(x,offset,c)
        end
    end
    function api.oval(x0,y0,x1,y1,c)
        local l,t,r,b = box(x0,y0,x1,y1)
        ellipse(l,t,r,b,c,false)
    end
    function api.ovalfill(x0,y0,x1,y1,c)
        local l,t,r,b = box(x0,y0,x1,y1)
        ellipse(l,t,r,b,c,true)
    end
    local function circle(x,y,r,c,filled)
        x,y,r = floor(x)-cx,floor(y)-cy,floor(r or 4)
        if r>=0 then ellipse(x-r,y-r,x+r,y+r,c,filled) end
    end
    function api.circ(x,y,r,c) circle(x,y,r,c,false) end
    function api.circfill(x,y,r,c) circle(x,y,r,c,true) end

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

    function api.sspr(sx,sy,sw,sh,x,y,w,h,fx,fy)
        sx,sy,sw,sh = floor(sx),floor(sy),floor(sw),floor(sh)
        x,y,w,h = floor(x)-cx,floor(y)-cy,floor(w or sw),floor(h or sh)
        if w<0 then x,w,fx = x+w,-w,not fx end
        if h<0 then y,h,fy = y+h,-h,not fy end
        if w==0 or h==0 or sw<=0 or sh<=0 then return end
        local patterned = floor(flags/2)%2==1
        if plain and not patterned and not fx and not fy and sw==8 and sh==8 and w==8 and h==8
            and sx>=0 and sy>=0 and sx<=120 and sy<=120 and sx%2==0
            and x>=left and x+8<=right and y>=top and y+8<=bottom
            and machine.gfx.bytes~=machine.video then
            return tile(sx,sy,x,y)
        end
        for j=max(0,top-y),min(h-1,bottom-1-y) do
            local v = floor(j*sh/h)
            if fy then v=sh-1-v end
            for i=max(0,left-x),min(w-1,right-1-x) do
                local u = floor(i*sw/w)
                if fx then u=sw-1-u end
                local c = draw[api.sget(sx+u,sy+v)%16]
                if c<16 then
                    if patterned then dot(x+i,y+j,secondary[c])
                    else write(machine.video,machine.background,x+i,y+j,c) end
                end
            end
        end
    end
    function api.spr(n,x,y,w,h,fx,fy)
        n = floor(n)
        api.sspr(n%16*8,floor(n/16)*8,(w or 1)*8,(h or 1)*8,x,y,nil,nil,fx,fy)
    end
end
