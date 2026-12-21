local loadcart = require("pico")
local palette = {
    0x000000ff, 0x1d2b53ff, 0x7e2553ff, 0x008751ff,
    0xab5236ff, 0x5f574fff, 0xc2c3c7ff, 0xfff1e8ff,
    0xff004dff, 0xffa300ff, 0xffec27ff, 0x00e436ff,
    0x29adffff, 0x83769cff, 0xff77a8ff, 0xffccaaff,
    -- Alternate display colors 128..143.
    0x291814ff, 0x111d35ff, 0x422136ff, 0x125359ff,
    0x742f29ff, 0x49333bff, 0xa28879ff, 0xf3ef7dff,
    0xbe1250ff, 0xff6c24ff, 0xa8e72eff, 0x00b543ff,
    0x065ab5ff, 0x754665ff, 0xff6e59ff, 0xff9d81ff,
}
local diagnostics = require("diagnostics")
local custom = love.filesystem.getInfo("game.p8") ~= nil
local name, source, failure, scroll = "game.p8", "", nil, 0
local stats, seconds, frames = false, 0, 0
local report = {}
local clock = love.timer.getTime
local profile = {clock=clock}
local function resetProfile()
    seconds, frames = 0, 0
    profile.update, profile.draw, profile.upload, profile.present = 0,0,0,0
    profile.ticks, profile.draws, profile.skips, profile.discarded, profile.presents = 0,0,0,0,0
end
resetProfile()
local cart, texture
local mapped = {}
local demo = love.filesystem.getInfo("graphics.p8") ~= nil
local soundTest = love.filesystem.getInfo("audio.p8") ~= nil
local libraryTest = love.filesystem.getInfo("stdlib.p8") ~= nil
local audioOK, underruns = true, 0
local elapsed = 0
local buttons = {dpleft=0, dpright=1, dpup=2, dpdown=3, b=4, a=5}
local pad, taps = nil, {}

local function failed(err)
    if type(err)~="table" then err=diagnostics.capture(err) end
    failure = diagnostics.format(err,name,source)
    p8audio.music(-1)
    p8audio.sfx(-1)
end

local function launch()
    local path = custom and "game.p8" or libraryTest and "stdlib.p8" or soundTest and "audio.p8"
        or demo and "graphics.p8" or "starfall.p8"
    name = path
    local text = assert(love.filesystem.read(path))
    if custom then
        local original = assert(love.filesystem.read("game.src"))
        name,source = original:match("^([^\n]+)\n(.*)$")
    else
        source = text
    end
    cart = loadcart(text,path,p8audio,diagnostics.capture)
    cart.profile = profile
    local present = love.graphics.present
    function love.graphics.present()
        local begin = clock()
        present()
        profile.present = profile.present + clock() - begin
        profile.presents = profile.presents + 1
    end
end

function love.load()
    pad = love.joystick.getJoysticks()[1]
    local ok,err = pcall(launch)
    if not ok then failed(err) end
end

function love.gamepadpressed(_, key)
    if key == "start" then love.event.quit() end
    if failure then
        if key=="dpup" then scroll=math.max(0,scroll-1) end
        if key=="dpdown" then scroll=math.max(0,math.min(#failure-8,scroll+1)) end
        return
    end
    if key=="y" then stats=not stats end
    local i = buttons[key]
    if i then taps[i] = true end
end

function love.update(dt)
    if failure then return end
    seconds = seconds+dt
    profile.discarded = profile.discarded + math.max(0,elapsed+dt-0.1)
    elapsed = math.min(elapsed+dt, 0.1)
    local period = 1/cart.hz
    if elapsed < period then
        return
    end
    while elapsed >= period do
        for key,i in pairs(buttons) do taps[i] = taps[i] or pad:isGamepadDown(key) end
        local ok,err = pcall(cart.step,taps,elapsed >= 2*period)
        if not ok then failed(err); return end
        taps = {}
        elapsed = elapsed-period
    end
    audioOK, underruns = p8audio.deviceStatus()
    local begin = clock()
    if not texture then
        texture = love.graphics.newImage(love.image.newImageData(128,128,"rgba8"))
        texture:setFilter("nearest","nearest")
    end
    for i=0,15 do
        local index = cart.display[i]
        mapped[i+1] = palette[index%16 + (index>=128 and 17 or 1)]
    end
    texture:uploadIndexed4(cart.video, mapped, cart.background)
    profile.upload = profile.upload + clock() - begin
    frames = frames+1
    if seconds>=1 then
        local function avg(total,count) return 1000*total/math.max(1,count) end
        report = {
            string.format("Target %d   Ticks %.1f/s",cart.hz,profile.ticks/seconds),
            string.format("Uploads %.1f/s   Skips %d",frames/seconds,profile.skips),
            string.format("Update %.2f ms",avg(profile.update,profile.ticks)),
            string.format("Draw %.2f ms",avg(profile.draw,profile.draws)),
            string.format("Upload %.2f ms",avg(profile.upload,frames)),
            string.format("Present %.2f ms",avg(profile.present,profile.presents)),
            string.format("Discarded %.1f ms",profile.discarded*1000),
            string.format("Lua %d KiB   Underruns %d",collectgarbage("count"),underruns),
        }
        resetProfile()
    end
end

function love.draw(screen)
    if screen=="bottom" and failure then
        love.graphics.print("CART ERROR",12,8)
        for i=1,8 do
            if failure[scroll+i] then love.graphics.print(failure[scroll+i],12,16+i*20) end
        end
        love.graphics.print(#failure>8 and "Up/down: scroll   START: exit" or "START: exit",12,210)
        return
    end
    if screen == "bottom" and not audioOK then
        love.graphics.print("Audio unavailable", 24, 188)
        love.graphics.print("Check sdmc:/3ds/dspfirm.cdc", 24, 208)
    end
    if screen == "bottom" and cart.stopped then
        love.graphics.print(cart.stopped, 24, 70)
        love.graphics.print("START: exit", 24, 122)
    elseif screen=="bottom" and stats then
        for i,line in ipairs(report) do love.graphics.print(line,12,4+(i-1)*22) end
        love.graphics.print("Y: back    START: exit",12,210)
    elseif screen=="bottom" and custom then
        love.graphics.print(name:gsub("[^ -~]","?"):sub(1,30),20,36)
        love.graphics.print("D-pad: move    B: O    A: X",20,82)
        love.graphics.print("Y: stats    START: exit",20,132)
    elseif screen == "bottom" and libraryTest then
        love.graphics.print("ORRERY", 24, 32)
        love.graphics.print("A: change colors", 24, 70)
        love.graphics.print("B: restart cart", 24, 96)
        love.graphics.print("START: exit", 24, 122)
    elseif screen == "bottom" and soundTest then
        love.graphics.print("AUDIO TEST", 24, 32)
        love.graphics.print("Left / right: select voice", 24, 70)
        love.graphics.print("A: play    B: toggle music", 24, 96)
        love.graphics.print("Down: silence   START: exit", 24, 122)
    elseif screen == "bottom" and demo then
        love.graphics.print("GRAPHICS TEST", 32, 44)
        love.graphics.print("A: scene / primitives", 32, 88)
        love.graphics.print("B: swap display colors", 32, 114)
        love.graphics.print("START: exit", 32, 150)
    elseif screen == "bottom" then
        love.graphics.print("STARFALL", 32, 44)
        love.graphics.print("Catch eight stars to win.", 32, 78)
        love.graphics.print("D-pad: move    A: boost", 32, 124)
        love.graphics.print("B: restart     START: exit", 32, 150)
    elseif texture then
        love.graphics.draw(texture,80,0,0,240/128,240/128)
    end
end
