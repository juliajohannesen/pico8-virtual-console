-- Original 3x5 glyphs. Each octal digit describes one row, left pixel first.
local rows = {
    a="25755", b="65656", c="34443", d="65556", e="74647", f="74644",
    g="34553", h="55755", i="72227", j="11152", k="55655", l="44447",
    m="57755", n="57555", o="25552", p="65644", q="25573", r="65655",
    s="34216", t="72222", u="55557", v="55552", w="55775", x="55255",
    y="55222", z="71247",
    ["0"]="75557", ["1"]="26227", ["2"]="71247", ["3"]="71317", ["4"]="55711",
    ["5"]="74617", ["6"]="34757", ["7"]="71122", ["8"]="75757", ["9"]="75716",
    [" "]="00000", ["!"]="22202", ['"']="55000", ["#"]="57575", ["$"]="36726",
    ["%"]="51245", ["&"]="25253", ["'"]="22000", ["("]="12421", [")"]="42124",
    ["*"]="05250", ["+"]="02720", [","]="00024", ["-"]="00700", ["."]="00002",
    ["/"]="11244", [":"]="02020", [";"]="02024", ["<"]="12421", ["="]="07070",
    [">"]="42124", ["?"]="71202", ["@"]="25743", ["["]="64446", ["\\"]="44211",
    ["]"]="31113", ["^"]="25000", ["_"]="00007", ["`"]="42000", ["{"]="32423",
    ["|"]="22222", ["}"]="62126", ["~"]="03500",
}
local glyphs = {}
for char, pattern in pairs(rows) do
    local dots = {}
    for y=0,4 do
        local row = string.byte(pattern,y+1)-48
        for x=0,2 do
            if math.floor(row / 2^(2-x))%2 == 1 then
                dots[#dots+1] = x
                dots[#dots+1] = y
            end
        end
    end
    glyphs[char] = dots
end

return function(api, machine)
    local margin = 0
    function api.cursor(x,y,col)
        local oldx, oldy = api.peek(0x5f26,2)
        api.poke(0x5f26,x,y)
        margin = x
        if col then api.color(col) end
        return oldx, oldy
    end

    function api.print(value,x,y,col)
        local newline = y == nil
        if newline then
            col, x, y = x, api.peek(0x5f26,2)
        else
            margin = x
        end
        if col then api.color(col) end
        local right = x
        local text = string.lower((api.tostr or tostring)(value))
        for i=1,#text do
            local char = string.sub(text,i,i)
            if char == "\0" then
                newline = false
                break
            elseif char == "\n" then
                x, y = margin, y+6
            else
                if newline and y>122 and math.floor(api.peek(0x5f36)/64)%2==0 then
                    for addr=0x6000,0x7fff-384 do api.poke(addr,api.peek(addr+384)) end
                    api.rectfill(0,122,127,127,0)
                    y = y-6
                end
                local dots = glyphs[char] or glyphs["?"]
                for j=1,#dots,2 do machine.textPixel(x+dots[j],y+dots[j+1]) end
                x = x+4
                right = math.max(right,x)
            end
        end
        if newline then x, y = margin, y+6 end
        api.poke(0x5f26,x,y)
        return right
    end
end
