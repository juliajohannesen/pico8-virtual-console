-- Called while the failed Lua stack is still intact. Only show cart frames.
local function capture(err)
    local frames = {}
    if debug and debug.getinfo then
        for level=2,64 do
            local info = debug.getinfo(level,"Sln")
            if not info then break end
            if string.match(info.source,"^@[^/]+%.p8$") and info.currentline>0 then
                frames[#frames+1] = {line=info.currentline,name=info.name or "cart"}
            end
        end
    end
    return {message=tostring(err),frames=frames}
end

local function format(report,name,source)
    local rows = {}
    local function append(text)
        -- The system font has no glyphs for arbitrary P8SCII bytes.
        text = string.gsub(text,"[^ -~]","?")
        for i=1,#text,32 do rows[#rows+1]=string.sub(text,i,i+31) end
    end
    local message = string.gsub(report.message,"^.-cartridge%.lua:%d+: ","")
    local first = report.frames[1]
    local line = first and first.line or tonumber(string.match(message,"%.p8:(%d+):"))
    append(name..(line and ":"..line or ""))
    append((string.gsub(message,"^.-%.p8:%d+: ","")))
    if line then
        local n=0
        for s in string.gmatch(source.."\n","([^\n]*)\n") do
            n=n+1
            if n==line then
                append("> "..string.gsub(string.gsub(s,"^%s+",""),"\r$",""))
                break
            end
        end
    end
    if first then
        append("Cart stack")
        for _,f in ipairs(report.frames) do append("  "..f.line.."  "..f.name) end
    end
    return rows
end

return {capture=capture,format=format}
