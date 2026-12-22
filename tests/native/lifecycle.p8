__lua__
local frame=0
function _init()
 assert(time()==0 and stat(7)==60 and peek(10)==0 and not old)
 if stat(6)=="again" then
  cls(7)
  stop("done")
  assert(false)
 end
 poke(0x5f5c,2,3)
end
function _update60()
 frame=frame+1
 assert(t()==frame/60)
 assert(btn(1)==(frame>=120))
 assert(btn(➡️)==btn(1) and btn(➡️,0)==btn(1) and not btn(➡️,1))
 -- Delay 2 and interval 3 in 30 Hz units become 4 and 6 at 60 Hz.
 assert(btnp(1)==(frame==120 or frame==124 or frame==130))
 if frame==131 then
  old=true
  poke(10,1)
  extcmd("video") extcmd("set_title","x")
  coresume(cocreate(function() run("again") end))
  assert(false)
 end
end
function _draw()
 assert(frame>0)
end
