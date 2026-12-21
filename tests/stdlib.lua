package.path = "tests/reference/?.lua;runtime/?.lua;" .. package.path
local loadcart = require("pico")
local function cart(source,audio)
    return loadcart("__lua__\n"..source,"library.p8",audio)
end

cart([[
    cls(2)
    camera(4,5)
    clip(0,0,1,1)
    pal(6,8)
    fillp(65535)
    poke(0x5f55,0x80)
    reset()
    pset(4,5)
    assert(pget(4,5)==6 and pget(0,0)==2 and peek(0x5f57)==128)
    local items={1,1,10,2,11,3,12}
    assert(count(items,1)==2)
    for v in all(items) do if v<10 then assert(del(items,v)==v) end end
    assert(count(items)==3 and deli(items)==12)
    assert(add(items,false,2)==false and deli(items,2)==false)
    local sum=0
    foreach(items,function(v) sum=sum+v end)
    assert(sum==21)
    local a={1,2,3}
    for v in all(a) do if v==1 then deli(a,3) end sum=sum+v end
    assert(sum==24)
    local t=pack(1,nil,3)
    assert(t.n==3 and select("#",unpack(t,1,t.n))==3)
    local m={__index={x=2}}
    assert(setmetatable(t,m).x==2 and getmetatable(t)==m and rawget(t,"x")==nil)
    assert(getmetatable("")==nil and os==nil and debug==nil and coroutine==nil)

    assert(sin(.25)==-1 and cos(.5)==-1 and cos(.25)==0)
    assert(atan2(0,-1)==.25 and atan2(0,1)==.75 and atan2(-1,0)==.5)
    assert(ceil(-1.2)==-1 and mid(8,-2,5)==5 and sgn(0)==1 and sqrt(-1)==0)
    srand(77)
    local x=rnd(10)
    srand(77)
    assert(x==rnd(10) and x>=0 and x<10 and rnd({42})==42 and rnd({})==nil)

    local f=split("1,,2,")
    assert(#f==4 and f[1]==1 and f[2]=="" and f[3]==2 and f[4]=="")
    assert(split("12345",2,false)[2]=="34" and split("1.2",".")[2]==2)
    assert(sub("hello",2,true)=="e" and sub("hello",-2)=="lo")
    assert(chr(ord("xyz",2,3))=="yz" and ord("",1)==nil and ord(chr(255))==255)
    assert(tostr()=="" and tostr(nil)=="[nil]" and tostr(10)=="10")
    assert(tostr(17,1)=="0x0011.0000" and tostr(17,2)=="1114112")
    assert(tostr(-.5,3)=="0xffff8000" and tonum("ffff8000",3)==-.5)
    assert(tonum("1114112",2)==17 and tonum("0b101.1")==5.5)
    assert(tonum("0xffff.8")==-.5 and tonum("ff",1)==255)
    assert(select("#",tonum("bad"))==0 and tonum("bad",4)==0)
    local co=cocreate(function(n) return yield(n,nil,3) end)
    local r=pack(coresume(co,7))
    assert(r.n==4 and r[1] and r[2]==7 and r[4]==3 and costatus(co)=="suspended")
    local ok,result=coresume(co,8)
    assert(ok and result==8 and costatus(co)=="dead")
    assert(not coresume(co))
    assert(stat(54)==-1 and stat(57)==false and stat(6)=="")
]])

cart("assert(stat(16)==3 and stat(46)==3 and stat(57))",{
    write=function() end,
    stat=function(i) return i==46 and 3 or 0 end
})
local c=cart([[
    function _init()
        assert(t()==0 and stat(7)==60 and peek(10)==0 and not old)
        if stat(6)=="again" then cls(7) stop("done") end
    end
    function _update60()
        old=true
        poke(10,1)
        coresume(cocreate(function() run("again") end))
        assert(false)
    end
]])
c.step({})
c.step({})
c.step({})
assert(c.stopped=="done" and c.background==119)
assert(cart('stop("init")').stopped=="init")
assert(not pcall(cart,'assert(false,"failed")'))

local file=assert(io.open(arg[1]))
local demo=loadcart(file:read("*a"),"stdlib.p8")
file:close()
demo.step({})
assert(demo.video[64*64+33]%16==10)
demo.step({[5]=true})
demo.step({[4]=true})
assert(demo.restart=="restarted")
demo.step({[4]=true})
demo.step({[4]=true})
assert(not demo.restart and not demo.stopped)
