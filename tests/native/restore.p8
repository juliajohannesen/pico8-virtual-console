__lua__
local count=0
local shared={value=1}
shared.self=shared
local co=cocreate(function()
 local n=0
 while true do
  n=n+1
  yield(n)
 end
end)
function _update()
 count=count+1
 local ok,n=coresume(co)
 assert(ok and n==count and shared.self==shared)
 shared.value=(shared.value+flr(rnd(123))+btn())%255
 poke(0x4300,shared.value)
 if btnp(1) then poke(0x4301,count) end
 if count%5==0 then sfx(0) end
 local garbage={}
 for i=1,200 do garbage[i]={i,count} end
end
function _draw()
 pset(count%128,flr(count/128),shared.value%16)
end
