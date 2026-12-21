-- Public cart functions. No references to host library tables leave this module.
local floor, min, max = math.floor, math.min, math.max
local tau = 2*math.pi
local scale = 65536

local function add(list, value, index)
    if index then table.insert(list,index,value) else list[#list+1] = value end
    return value
end

-- Each iterator observes removals independently, including equal neighbours.
local removed = setmetatable({}, {__mode="k"})
local function deli(list,index)
    index = index or #list
    if index>=1 and index<=#list then
        removed[list] = {index=index}
        return table.remove(list,index)
    end
end

local function del(list, value)
    for i=1,#list do
        if list[i]==value then return deli(list,i) end
    end
end

local function count(list, value)
    if value==nil then return #list end
    local n = 0
    for i=1,#list do if list[i]==value then n=n+1 end end
    return n
end

local function all(list)
    local i, seen = 0,removed[list]
    return function()
        local change = removed[list]
        if change==seen or change.index>i then i=i+1 end
        seen = change
        while i<=#list and list[i]==nil do i=i+1 end
        return list[i]
    end
end

local function foreach(list, fn)
    for value in all(list) do fn(value) end
end

local function pack(...)
    return {n=select("#",...), ...}
end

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

local function signed(n, modulus)
    return (n+modulus/2)%modulus-modulus/2
end
local function flags(f)
    if f==true then return 1 end
    return floor(f or 0)
end

local function tostr(...)
    if select("#",...)==0 then return "" end
    local value, mode = ...
    local kind = type(value)
    if kind=="string" or kind=="boolean" then return tostring(value) end
    if kind~="number" then return "["..kind.."]" end
    local f = flags(mode)%4
    if f==0 then
        if value==0 then return "0" end
        return (string.format("%.4f",value):gsub("%.?0+$",""))
    end
    local bits = floor(value*scale)
    if f==2 then return string.format("%.0f",signed(bits,4294967296)) end
    return string.format(f==1 and "0x%04x.%04x" or "0x%04x%04x",
                         floor(bits/scale)%scale,bits%scale)
end

local function number(value, f)
    if type(value)=="number" then return value end
    if type(value)~="string" then return nil end
    if f%2==1 then
        local digits = value:gsub("[^%x]","0")
        return tonumber(digits:sub(-8),16)
    end
    local sign, prefix, whole, frac = value:match("^%s*([+-]?)0([bBxX])(%x+)%.?(%x*)%s*$")
    if not prefix then return tonumber(value) end
    local base = prefix:lower()=="x" and 16 or 2
    if base==2 and (whole..frac):find("[^01]") then return nil end
    local digits = base==2 and 16 or 4
    local n = tonumber(whole:sub(-digits),base)
    frac = frac:sub(1,digits)
    if #frac>0 then n=n+tonumber(frac,base)/base^#frac end
    return sign=="-" and -n or n
end

local function tonum(value, mode)
    local f = flags(mode)
    local n = number(value,f)
    if not n then
        if floor(f/4)%2==1 then return 0 end
        return
    end
    if floor(f/2)%2==1 then return signed(floor(n),4294967296)/scale end
    return signed(n,scale)
end

local function split(str, sep, convert)
    local out = {}
    local function push(s)
        local n
        if convert~=false then n=tonum(s) end
        out[#out+1] = n or s
    end
    sep = sep or ","
    if sep=="" or type(sep)=="number" then
        local width = sep=="" and 1 or max(1,floor(sep))
        for i=1,#str,width do push(str:sub(i,i+width-1)) end
    else
        local pos = 1
        while true do
            local a,b = str:find(sep,pos,true)
            if not a then push(str:sub(pos)); break end
            push(str:sub(pos,a-1))
            pos = b+1
        end
    end
    return out
end

local function sub(s,first,last)
    if last~=nil and type(last)~="number" then last=first end
    return string.sub(s,first,last)
end
local function ord(s,index,n)
    index = index or 1
    if type(s)~="string" or index<1 or index>#s then return nil end
    return string.byte(s,index,index+(n or 1)-1)
end
local function chr(...)
    local chars = {}
    for i=1,select("#",...) do chars[i]=string.char(floor(select(i,...))%256) end
    return table.concat(chars)
end

local functions = {
    add=add, del=del, deli=deli, count=count, all=all, foreach=foreach,
    pairs=pairs, ipairs=ipairs, next=next, pack=pack, unpack=unpack, select=select,
    type=type, setmetatable=setmetatable, rawget=rawget, rawset=rawset, rawequal=rawequal,
    getmetatable=function(t) if type(t)=="table" then return getmetatable(t) end end,
    rawlen=rawlen or function(t) return #t end,
    flr=floor, ceil=math.ceil, min=min, max=max, mid=mid, abs=math.abs,
    sqrt=function(x) return math.sqrt(max(0,x)) end,
    sgn=function(x) return x<0 and -1 or 1 end,
    sin=sin, cos=function(t) return sin(t-0.25) end, atan2=atan2,
    sub=sub, split=split, tostr=tostr, tonum=tonum, chr=chr, ord=ord,
    cocreate=coroutine.create, costatus=coroutine.status, yield=coroutine.yield,
    assert=assert, printh=function(value) print(tostr(value)) end,
}

return function(api)
    for name, fn in pairs(functions) do api[name]=api[name] or fn end
    if not api.rnd then random(api) end
end
