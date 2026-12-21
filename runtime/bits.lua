-- Bitwise operations see the raw 32 bits of a signed 16.16 number.
local floor = math.floor
local scale, modulus = 65536, 4294967296
local function raw(n)
    return floor(n * scale) % modulus
end

local function signed(n)
    n = n % modulus
    return n >= 2147483648 and n - modulus or n
end

-- LÖVE Potion and LuaJIT provide Lua BitOp. Plain Lua 5.1 does not.
local function intersection(x, y)
    if bit then return bit.band(x, y) % modulus end
    local mask, out = 1, 0
    while x > 0 and y > 0 do
        if x%2 == 1 and y%2 == 1 then out = out + mask end
        x, y, mask = floor(x/2), floor(y/2), mask*2
    end
    return out
end

local function shift(x, n, arithmetic)
    if n >= 32 then return 0 end
    if n >= 0 then return x * 2^n end
    if arithmetic then x = signed(x) end
    return floor(x / 2^math.min(-n, 32))
end

local function rotate(x, n)
    n = n%32
    return x * 2^n % modulus + floor(x / 2^(32-n))
end

local operations = {
    band = intersection,
    bor  = function(x,y) return x + y - intersection(x,y) end,
    bxor = function(x,y) return x + y - 2*intersection(x,y) end,
    bnot = function(x) return -x-1 end,
    shl  = function(x,n) return shift(x,n,true) end,
    shr  = function(x,n) return shift(x,-n,true) end,
    lshr = function(x,n) return shift(x,-n,false) end,
    rotl = rotate,
    rotr = function(x,n) return rotate(x,-n) end,
}

local function number(value)
    if type(value) == "number" then return value end
    return 0
end

local function operator(name, fn)
    local mask = name == "band" or name == "bor" or name == "bxor"
    return function(x,y)
        if type(x) ~= "number" or (name ~= "bnot" and type(y) ~= "number") then
            error("numeric operand required for "..name, 2)
        end
        local arg = mask and raw(y) or floor(y or 0)
        return signed(fn(raw(x), arg)) / scale
    end
end

return function(api)
    api.__p8bits = {}
    for name, fn in pairs(operations) do
        local op = operator(name, fn)
        api.__p8bits[name] = op
        api[name] = function(x,y) return op(number(x), number(y)) end
    end
end
