pico-8 cartridge // http://www.pico-8.com
version 42
__lua__
-- orrery
function recolor()
 foreach(planets,function(p) p.c=rnd(colors) end)
end

function orbit()
 while true do
  for p in all(planets) do
   p.angle+=p.speed
   p.x=64+cos(p.angle)*p.r
   p.y=64+sin(p.angle)*p.r
  end
  yield()
 end
end

function _init()
 srand(42)
 colors=split("8,9,11,12,13,14,15")
 planets={}
 for i=1,4 do
  add(planets,{r=i*11,angle=rnd(),speed=0.012/i})
 end
 recolor()
 animation=cocreate(orbit)
end

function _update()
 if (btnp(4)) run("restarted")
 if (btnp(5)) recolor()
 assert(coresume(animation))
end

function _draw()
 cls()
 print("orrery",52,3,7)
 circfill(64,64,6,9)
 circfill(63,63,4,10)
 for p in all(planets) do
  circ(64,64,p.r,1)
  circfill(p.x,p.y,3,p.c)
  pset(p.x-1,p.y-1,7)
 end
 print(stat(6),3,119,11)
 print(tostr(stat(7)).." fps",101,119,6)
end
