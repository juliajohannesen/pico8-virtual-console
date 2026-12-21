package.path = "tests/reference/?.lua;runtime/?.lua;" .. package.path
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
assert(rows[1]=="custom.p8:3" and string.find(table.concat(rows),"> score+=missing()",1,true))
assert(load('stop("done")').stopped=="done")
assert(load('run("next")').restart=="next")
