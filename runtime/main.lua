local loadcart = require("pico")
local palette = {
    0x000000ff, 0x1d2b53ff, 0x7e2553ff, 0x008751ff,
    0xab5236ff, 0x5f574fff, 0xc2c3c7ff, 0xfff1e8ff,
    0xff004dff, 0xffa300ff, 0xffec27ff, 0x00e436ff,
    0x29adffff, 0x83769cff, 0xff77a8ff, 0xffccaaff,
}
local cart, texture
local elapsed = 0
local buttons = {dpleft=0, dpright=1, dpup=2, dpdown=3, b=4, a=5}
local pad, taps = nil, {}

function love.load()
    pad = love.joystick.getJoysticks()[1]
    local name = "starfall.p8"
    cart = loadcart(assert(love.filesystem.read(name)),name)
end

function love.gamepadpressed(_, key)
    if key == "start" then love.event.quit() end
    local i = buttons[key]
    if i then taps[i] = true end
end

function love.update(dt)
    elapsed = math.min(elapsed+dt, 0.1)
    local period = 1/cart.hz
    if elapsed < period then return end
    while elapsed >= period do
        for key,i in pairs(buttons) do taps[i] = taps[i] or pad:isGamepadDown(key) end
        cart.step(taps, elapsed >= 2*period)
        taps = {}
        elapsed = elapsed-period
    end
    if not texture then
        texture = love.graphics.newImage(love.image.newImageData(128,128,"rgba8"))
        texture:setFilter("nearest","nearest")
    end
    texture:uploadIndexed4(cart.video, palette, cart.background)
end

function love.draw(screen)
    if screen == "bottom" then
        love.graphics.print("STARFALL", 32, 44)
        love.graphics.print("Catch eight stars to win.", 32, 78)
        love.graphics.print("D-pad: move    A: boost", 32, 124)
        love.graphics.print("B: restart     START: exit", 32, 150)
    elseif texture then
        love.graphics.draw(texture,80,0,0,240/128,240/128)
    end
end
