__lua__
-- A custom main loop, with flip() at every level the console must suspend.
local frames=0
local function wait()
 frames=frames+1
 local now=t()
 flip()
 assert(flr((t()-now)*30+.5)==1)
end
poke(0x4300,1)
wait()
foreach({1,2},wait)
assert(frames==3 and flr(t()*30+.5)==3)
-- flip() in a coroutine pauses the cart; yield() still returns to its owner.
local co=cocreate(function(a)
 for i=1,2 do wait() a=a+yield(a) end
 return "end"
end)
local ok,v=coresume(co,5)
assert(ok and v==5 and frames==4)
ok,v=coresume(co,2)
assert(ok and v==7 and frames==5)
ok,v=coresume(co,0)
assert(ok and v=="end" and costatus(co)=="dead")
setmetatable(_ENV,{__index=function(_,k) if k=="lazy" then wait() return 9 end end})
assert(lazy==9 and frames==6)
for i=1,24 do wait() end
function _init() wait() poke(0x4300,2) end
local updates,draws=0,0
function _update()
 assert(updates==draws)
 if updates==5 then wait() end
 updates=updates+1
end
function _draw()
 if draws==7 then wait() end
 draws=draws+1
 assert(updates==draws)
 if draws==60 then
  assert(frames==33)
  cls(7)
  stop()
 end
end
