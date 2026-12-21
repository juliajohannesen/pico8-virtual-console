local floor, min, max = math.floor, math.min, math.max
local tau = 2*math.pi
local scale = 65536

local function mid(a,b,c) return max(min(a,b),min(max(a,b),c)) end
local function sin(turns)
    local t = turns%1
    if t==0 or t==0.5 then return 0 end
    return -math.sin(t*tau)
end

local function atan2(dx,dy)
    if dx==0 and dy==0 then return 0 end
    return (math.atan2(-dy,dx)/tau)%1
end

local function random(api)
    -- Park-Miller, per cartridge. The product fits exactly in a Lua double.
    local state
    function api.srand(seed)
        state = floor(seed*scale)%2147483646+1
    end
    api.srand(os and os.time and os.time() + (os.clock and os.clock() or 0) or 1)
    function api.rnd(limit)
        state = state*16807%2147483647
        local fraction = state/2147483647
        if type(limit)=="table" then
            if #limit==0 then return nil end
            return limit[1+floor(fraction*#limit)]
        end
        return floor(fraction*(limit or 1)*scale)/scale
    end
end

local functions = {
    flr=floor, ceil=math.ceil, min=min, max=max, mid=mid, abs=math.abs,
    sqrt=function(x) return math.sqrt(max(0,x)) end,
    sgn=function(x) return x<0 and -1 or 1 end,
    sin=sin, cos=function(t) return sin(t-0.25) end, atan2=atan2,
}

return function(api)
    for name, fn in pairs(functions) do api[name]=fn end
    random(api)
end
