-- Public cart functions. No references to host library tables leave this module.
local removed = setmetatable({}, {__mode="k"})
local native = type(flr)=="function" and type(tostr)=="function"

local function add(list, value, index)
    if index then table.insert(list,index,value) else list[#list+1] = value end
    return value
end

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
    if list==nil then return function() return nil end end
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

local function sub(s,first,last)
    if last~=nil and type(last)~="number" then last=first end
    return string.sub(s,first,last)
end

-- Double-number fallbacks used by the host reference harness and by Lua 5.1
-- hosts. z8lua provides the PICO-8 builtins natively and skips these.
local scale = 65536
local function signed(n, modulus)
    return (n+modulus/2)%modulus-modulus/2
end
local function flags(f)
    if f==true then return 1 end
    return math.floor(f or 0)
end
local function fallback_tostr(...)
    if select("#",...)==0 then return "" end
    local value, mode = ...
    local kind = type(value)
    if kind=="string" or kind=="boolean" then return tostring(value) end
    if kind~="number" then return "["..kind.."]" end
    local f = flags(mode)%4
    if f==0 then
        if value==0 then return "0" end
        return (string.gsub(string.format("%.4f",value),"%.?0+$",""))
    end
    local bits = math.floor(value*scale)
    if f==2 then return string.format("%.0f",signed(bits,4294967296)) end
    return string.format(f==1 and "0x%04x.%04x" or "0x%04x%04x",
                         math.floor(bits/scale)%scale,bits%scale)
end
local function fallback_number(value, f)
    if type(value)=="number" then return value end
    if type(value)~="string" then return nil end
    if f%2==1 then
        local digits = string.gsub(value,"[^%x]","0")
        return tonumber(string.sub(digits,-8),16)
    end
    local sign, prefix, whole, frac = string.match(value,"^%s*([+-]?)0([bBxX])(%x+)%.?(%x*)%s*$")
    if not prefix then return tonumber(value) end
    local base = string.lower(prefix)=="x" and 16 or 2
    if base==2 and string.find(whole..frac,"[^01]") then return nil end
    local digits = base==2 and 16 or 4
    local n = tonumber(string.sub(whole,-digits),base)
    frac = string.sub(frac,1,digits)
    if #frac>0 then n=n+tonumber(frac,base)/base^#frac end
    return sign=="-" and -n or n
end
local function fallback_tonum(value, mode)
    local f = flags(mode)
    local n = fallback_number(value,f)
    if not n then
        if math.floor(f/4)%2==1 then return 0 end
        return
    end
    if math.floor(f/2)%2==1 then return signed(math.floor(n),4294967296)/scale end
    return signed(n,scale)
end
local function fallback_split(str, sep, convert)
    local out = {}
    local function push(s)
        local n
        if convert~=false then n=fallback_tonum(s) end
        out[#out+1] = n or s
    end
    sep = sep or ","
    if sep=="" or type(sep)=="number" then
        local width = sep=="" and 1 or math.max(1,math.floor(sep))
        for i=1,#str,width do push(string.sub(str,i,i+width-1)) end
    else
        local pos = 1
        while true do
            local a,b = string.find(str,sep,pos,true)
            if not a then push(string.sub(str,pos)); break end
            push(string.sub(str,pos,a-1))
            pos = b+1
        end
    end
    return out
end
local function fallback_ord(s,index,n)
    index = index or 1
    if type(s)~="string" or index<1 or index>#s then return nil end
    return string.byte(s,index,index+(n or 1)-1)
end
local function fallback_chr(...)
    local chars = {}
    for i=1,select("#",...) do chars[i]=string.char(math.floor(select(i,...))%256) end
    return table.concat(chars)
end

local functions = {
    add=add, del=del, deli=deli, count=count, all=all, foreach=foreach,
    pairs=pairs, ipairs=ipairs, next=next, pack=pack,
    unpack=table.unpack or unpack, select=select,
    type=type, setmetatable=setmetatable, rawget=rawget, rawset=rawset, rawequal=rawequal,
    getmetatable=function(t) if type(t)=="table" then return getmetatable(t) end end,
    rawlen=rawlen or function(t) return #t end,
    sub=sub,
    split=native and split or fallback_split,
    tostr=native and tostr or fallback_tostr,
    tonum=native and tonum or fallback_tonum,
    chr=native and chr or fallback_chr,
    ord=native and ord or fallback_ord,
    cocreate=coroutine.create, costatus=coroutine.status, yield=coroutine.yield,
    assert=assert, printh=function(value) print(native and tostr(value) or fallback_tostr(value)) end,
}
if native then
    functions.max=max
    functions.min=min
    functions.mid=mid
    functions.ceil=ceil
    functions.flr=flr
    functions.cos=cos
    functions.sin=sin
    functions.atan2=atan2
    functions.sqrt=sqrt
    functions.abs=abs
    functions.sgn=sgn
    functions.band=band
    functions.bor=bor
    functions.bxor=bxor
    functions.bnot=bnot
    functions.shl=shl
    functions.shr=shr
    functions.lshr=lshr
    functions.rotl=rotl
    functions.rotr=rotr
end

return function(api)
    for name, fn in pairs(functions) do api[name]=fn end
end
