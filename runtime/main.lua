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
local cart, texture
local mapped = {}
local demo = love.filesystem.getInfo("graphics.p8") ~= nil
local soundTest = love.filesystem.getInfo("audio.p8") ~= nil
local libraryTest = love.filesystem.getInfo("stdlib.p8") ~= nil
local audioOK = true
local elapsed = 0
local buttons = {dpleft=0, dpright=1, dpup=2, dpdown=3, b=4, a=5}
local pad, taps = nil, {}

function love.load()
    pad = love.joystick.getJoysticks()[1]
    local name = libraryTest and "stdlib.p8" or soundTest and "audio.p8" or demo and "graphics.p8" or "starfall.p8"
    cart = loadcart(assert(love.filesystem.read(name)),name,p8audio)
end

function love.gamepadpressed(_, key)
    if key == "start" then love.event.quit() end
    local i = buttons[key]
    if i then taps[i] = true end
end

function love.update(dt)
    elapsed = math.min(elapsed+dt, 0.1)
    local period = 1/cart.hz
    if elapsed < period then
        audioOK = p8audio.pump()
        return
    end
    while elapsed >= period do
        for key,i in pairs(buttons) do taps[i] = taps[i] or pad:isGamepadDown(key) end
        cart.step(taps, elapsed >= 2*period)
        taps = {}
        elapsed = elapsed-period
    end
    audioOK = p8audio.pump()
    if not texture then
        texture = love.graphics.newImage(love.image.newImageData(128,128,"rgba8"))
        texture:setFilter("nearest","nearest")
    end
    for i=0,15 do
        local index = cart.display[i]
        mapped[i+1] = palette[index%16 + (index>=128 and 17 or 1)]
    end
    texture:uploadIndexed4(cart.video, mapped, cart.background)
end

function love.draw(screen)
    if screen == "bottom" and not audioOK then
        love.graphics.print("Audio unavailable", 24, 188)
        love.graphics.print("Check sdmc:/3ds/dspfirm.cdc", 24, 208)
    end
    if screen == "bottom" and cart.stopped then
        love.graphics.print(cart.stopped, 24, 70)
        love.graphics.print("START: exit", 24, 122)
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
