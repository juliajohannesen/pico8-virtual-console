__lua__
local n=0
local co=cocreate(function()
 while true do n=(n+btn()+flr(rnd(9)))%255 poke(0x4302,peek(0x4302)+1) flip() if n%3==0 then yield() end end
end)
while true do
 coresume(co)
 poke(0x4300,n,peek(0x4301)+1)
 pset(n,n%128,8)
 flip()
end
