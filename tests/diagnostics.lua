package.path = "runtime/?.lua;" .. package.path
local diagnostics = require("diagnostics")
local loadcart = require("pico")
local function load(source)
    return loadcart("__lua__\n"..source,"game.p8",nil,diagnostics.capture)
end

local ok,err = pcall(load,"function _init() missing() end")
assert(not ok and err.frames[1].line==2)
local cart = load([[
function crash()
  score = score + (missing())
end
function _draw()
  crash()
end
]])
ok,err = pcall(cart.step,{})
assert(not ok and err.frames[1].line==3 and err.frames[2].line==6)
local rows = diagnostics.format(err,"custom.p8","__lua__\nfunction crash()\n score+=missing()\n")
assert(rows[1]=="custom.p8:3" and table.concat(rows):find("> score+=missing()",1,true))
assert(load('stop("done")').stopped=="done")
assert(load('run("next")').restart=="next")

-- Exercise the entry point without a display, including errors before the
-- first texture upload and navigating long messages after the cart stops.
local text,printed,quit
local noop = function() end
p8audio = {write=noop,music=noop,sfx=noop,deviceStatus=function() return true,3 end}
love = {
    timer={getTime=os.clock},
    filesystem={
        getInfo=function(path) return path=="game.p8" or nil end,
        read=function(path) return path=="game.src" and "custom.p8\n"..text or text end,
    },
    joystick={getJoysticks=function() return {{isGamepadDown=function() return false end}} end},
    graphics={
        present=noop,
        print=function(s) printed[#printed+1]=s end,
        newImage=function() return {setFilter=noop,uploadIndexed4=noop} end,
    },
    image={newImageData=noop},
    event={quit=function() quit=true end},
}
local function screen()
    printed={}
    love.draw("bottom")
    return table.concat(printed,"\n")
end
local function start(code)
    text="__lua__\n"..code
    dofile("runtime/main.lua")
    love.load()
end
start("function _update() end")
for i=1,31 do love.update(1/30) end
assert(screen():find("custom.p8",1,true))
love.gamepadpressed(nil,"y")
assert(screen():find("Ticks 30.0/s",1,true) and screen():find("Lua ",1,true))
assert(screen():find("Underruns 3",1,true))
love.graphics.present()
love.update(1.2)
assert(screen():find("Skips 2",1,true) and screen():find("Discarded 1100.0 ms",1,true))
start("function _update() assert(false,'"..string.rep("a",300).."') end")
love.update(1/30)
local before=screen()
assert(before:find("CART ERROR") and before:find("custom.p8:2",1,true))
love.gamepadpressed(nil,"dpdown")
assert(screen()~=before)
love.gamepadpressed(nil,"dpup")
assert(screen()==before)
love.gamepadpressed(nil,"start")
assert(quit)
start("x=1\n__gfx__\n123")
love.update(1/30)
assert(screen():find("invalid gfx row at line 4",1,true))
