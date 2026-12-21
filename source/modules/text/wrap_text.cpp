#include "Text.hpp"
#include "modules/graphics/Graphics.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

namespace p8 {
namespace {
// 3x5 typeface, one octal digit per row, ASCII space through tilde.
constexpr unsigned glyphs[] = {
    000000, 022202, 055000, 057575, 036726, 051245, 025253, 022000,
    012421, 042124, 005250, 002720, 000024, 000700, 000002, 011244,
    075557, 026227, 071247, 071317, 055711, 074617, 034757, 071122,
    075757, 075716, 002020, 002024, 012421, 007070, 042124, 071202,
    025743, 025755, 065656, 034443, 065556, 074647, 074644, 034553,
    055755, 072227, 011152, 055655, 044447, 057755, 057555, 025552,
    065644, 025573, 065655, 034216, 072222, 055557, 055552, 055775,
    055255, 055222, 071247, 064446, 044211, 031113, 025000, 000007,
    042000, 025755, 065656, 034443, 065556, 074647, 074644, 034553,
    055755, 072227, 011152, 055655, 044447, 057755, 057555, 025552,
    065644, 025573, 065655, 034216, 072222, 055557, 055552, 055775,
    055255, 055222, 071247, 032423, 022222, 062126, 003500,
};
Text& text(lua_State* L) {
    return *static_cast<Text*>(lua_touserdata(L,lua_upvalueindex(1)));
}
int coord(lua_State* L,int arg) {
    double n=luaL_checknumber(L,arg);
    if (!std::isfinite(n)) luaL_error(L,"invalid text argument");
    return int(std::clamp(std::floor(n),-1e7,1e7));
}
int cursor(lua_State* L) {
    auto& t=text(L);
    auto& m=t.graphics.mem;
    int x=coord(L,1), y=coord(L,2);
    if (!lua_isnoneornil(L,3)) m.write(0x5f25,coord(L,3));
    lua_pushinteger(L,m.read(0x5f26));
    lua_pushinteger(L,m.read(0x5f27));
    m.write(0x5f26,x);
    m.write(0x5f27,y);
    t.margin=x;
    return 2;
}
int print(lua_State* L) {
    auto& t=text(L);
    auto& m=t.graphics.mem;
    bool newline=lua_isnoneornil(L,3);
    int x=newline ? m.read(0x5f26) : coord(L,2);
    int y=newline ? m.read(0x5f27) : coord(L,3);
    int color=newline ? 2 : 4;
    if (!lua_isnoneornil(L,color)) m.write(0x5f25,coord(L,color));
    if (!newline) t.margin=x;
    int right=x;
    lua_settop(L,1);
    lua_pushvalue(L,lua_upvalueindex(2));
    lua_insert(L,1);
    lua_call(L,1,1);
    size_t len;
    auto bytes=reinterpret_cast<const unsigned char*>(luaL_checklstring(L,-1,&len));
    for (size_t i=0;i<len;++i) {
        unsigned c=bytes[i];
        if (!c) { newline=false; break; }
        if (c=='\n') { x=t.margin; y+=6; continue; }
        if (newline && y>122 && !(m.read(0x5f36)&64)) {
            std::memmove(m.screen(),m.screen()+384,8192-384);
            t.graphics.rectfill(0,122,127,127,0);
            y-=6;
        }
        unsigned glyph=glyphs[(c>=32 && c<=126 ? c : '?')-32];
        for (int dy=0;dy<5;++dy)
            for (int dx=0;dx<3;++dx)
                if (glyph & (1u<<(14-dy*3-dx))) t.graphics.textPixel(x+dx,y+dy);
        x+=4;
        right=std::max(right,x);
    }
    m.write(0x5f26,newline ? t.margin : x);
    m.write(0x5f27,newline ? y+6 : y);
    lua_pushinteger(L,right);
    return 1;
}
}

void Text::install(lua_State* L) {
    margin = 0;
    lua_pushlightuserdata(L,this);
    lua_pushcclosure(L,cursor,1);
    lua_setfield(L,-2,"cursor");
    lua_pushlightuserdata(L,this);
    lua_getfield(L,-2,"tostr");
    lua_pushcclosure(L,print,2);
    lua_setfield(L,-2,"print");
}
}
