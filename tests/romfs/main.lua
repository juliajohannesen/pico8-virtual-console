local count, status = 0, "A: increment and save"

function love.load()
    if love.filesystem.getInfo("counter.txt") then
        count = tonumber((love.filesystem.read("counter.txt"))) or 0
    end
end

function love.gamepadpressed(_, button)
    if button == "a" then
        count = count + 1
        local ok = love.filesystem.write("counter.txt", tostring(count))
        status = ok and "Saved! A: increment again" or "Save failed"
    elseif button == "start" then
        love.event.quit()
    end
end

function love.draw(screen)
    if screen == "bottom" then
        love.graphics.print(status, 24, 88)
        love.graphics.print("START: exit", 24, 120)
    else
        love.graphics.print("hello from romfs!", 32, 80)
        love.graphics.print("Counter: " .. count, 32, 120)
    end
end
