#include "Graphics.hpp"
#include <algorithm>
#include <cmath>
#include <lua.h>
#include <lauxlib.h>

namespace p8 {
namespace {
Graphics& graphics(lua_State* L) {
    return *static_cast<Graphics*>(lua_touserdata(L,lua_upvalueindex(1)));
}
int integer(lua_State* L,int i,int fallback=0,int scale=1) {
    double n=double(luaL_optnumber(L,i,fallback))*scale;
    if (!std::isfinite(n)) luaL_error(L,"invalid graphics argument");
    return int(std::clamp(std::floor(n),-1.e8,1.e8));
}
// A colour parameter becomes the current colour, so later calls without one
// (including print) use it. It may also carry its own fill pattern.
int ink(lua_State* L,Graphics& g,int i,int fallback) {
    int color=integer(L,i,fallback);
    if (lua_isnoneornil(L,i)) return color;
    g.mem.write(0x5f25,color);
    if ((color&0x1000) && (g.mem.read(0x5f34)&1)) {
        double n=double(lua_tonumber(L,i));
        g.mem.write16(0x5f31,int((n-std::floor(n))*65536));
        g.mem.write(0x5f33,(color&0x100 ? 4 : 0)|(color&0x200 ? 2 : 0)|(color&0x400 ? 1 : 0));
    }
    return color;
}
int ink(lua_State* L,Graphics& g,int i) { return ink(L,g,i,g.pen()); }
int camera(lua_State* L) {
    auto& m=graphics(L).mem;
    int x=integer(L,1), y=integer(L,2);
    lua_pushinteger(L,m.read16(0x5f28));
    lua_pushinteger(L,m.read16(0x5f2a));
    m.write16(0x5f28,x); m.write16(0x5f2a,y);
    return 2;
}
int clip(lua_State* L) {
    auto& g=graphics(L);
    int x=integer(L,1),y=integer(L,2);
    int l=g.mem.read(0x5f20),t=g.mem.read(0x5f21);
    int r=std::min(128,int(g.mem.read(0x5f22))), b=std::min(128,int(g.mem.read(0x5f23)));
    // Clip boundaries round after adding the span, even for fractional origins.
    auto edge=[&](int i) {
        double sum=double(luaL_optnumber(L,i,0))+double(luaL_optnumber(L,i+2,128));
        if (!std::isfinite(sum)) luaL_error(L,"invalid clip boundary");
        return int(std::clamp(sum,0.,128.));
    };
    g.clip(x,y,edge(1),edge(2),lua_toboolean(L,5));
    for (int value : {l,t,r-l,b-t}) lua_pushinteger(L,value);
    return 4;
}
int color(lua_State* L) {
    auto& g=graphics(L);
    int old=g.pen(), c=ink(L,g,1,6);
    lua_pushinteger(L,old);
    g.mem.write(0x5f25,c);
    return 1;
}
int fillp(lua_State* L) {
    auto& m=graphics(L).mem;
    int pattern=integer(L,1),flags=integer(L,1,0,8)&7;
    lua_pushnumber(L,uint16_t(m.read16(0x5f31))+m.read(0x5f33)/8.);
    m.write16(0x5f31,pattern); m.write(0x5f33,flags);
    return 1;
}
int remap(Graphics& g,int index,int value,int p) {
    index &= 15;
    if (p==2) {
        int old=g.secondary[index]; g.secondary[index]=value; return old;
    }
    int address=(p==1 ? 0x5f10 : 0x5f00)+index;
    int old=g.mem.read(address);
    g.mem.write(address,p==1 ? value : (old&240)|(value&15));
    return p==1 ? old : old&15;
}
int pal(lua_State* L) {
    auto& g=graphics(L);
    if (lua_istable(L,1)) {
        int p=integer(L,2);
        lua_pushnil(L);
        while (lua_next(L,1)) {
            remap(g,integer(L,-2),integer(L,-1),p);
            lua_pop(L,1);
        }
        return 0;
    }
    if (lua_isnoneornil(L,2)) { g.pal(integer(L,1,-1)); return 0; }
    lua_pushinteger(L,remap(g,integer(L,1),integer(L,2),integer(L,3)));
    return 1;
}
int palt(lua_State* L) {
    auto& m=graphics(L).mem;
    bool mask=lua_isnoneornil(L,2);
    int arg=integer(L,1,32768),old=0;
    for (int i=0;i<(mask ? 16 : 1);++i) {
        int addr=0x5f00+(mask ? i : arg&15);
        int value=m.read(addr);
        old=old*2+(value>=16);
        bool transparent=mask ? arg&(0x8000>>i) : lua_toboolean(L,2);
        m.write(addr,(value&15)+(transparent ? 16 : 0));
    }
    if (mask) lua_pushinteger(L,old); else lua_pushboolean(L,old);
    return 1;
}
int cls(lua_State* L) {
    graphics(L).cls(integer(L,1));
    lua_getfield(L,lua_upvalueindex(2),"cursor");
    if (lua_isfunction(L,-1)) {
        lua_pushinteger(L,0); lua_pushinteger(L,0);
        lua_call(L,2,0);
    }
    return 0;
}
template<bool sprite> int get(lua_State* L) {
    lua_pushinteger(L,graphics(L).get(integer(L,1),integer(L,2),sprite));
    return 1;
}
template<bool sprite> int set(lua_State* L) {
    auto& g=graphics(L);
    g.set(integer(L,1),integer(L,2),sprite ? integer(L,3,g.pen()) : ink(L,g,3),sprite);
    return 0;
}
int line(lua_State* L) {
    auto& g=graphics(L);
    if (lua_isnoneornil(L,1)) { g.connected=false; return 0; }
    bool next=lua_isnoneornil(L,4);
    int x=integer(L,1),y=integer(L,2);
    int endX=next ? x : integer(L,3),endY=next ? y : integer(L,4);
    if (!next || g.connected)
        g.line(next ? g.lastX : x,next ? g.lastY : y,endX,endY,ink(L,g,next ? 3 : 5));
    g.connected=true; g.lastX=endX; g.lastY=endY;
    return 0;
}
template<bool fill> int rect(lua_State* L) {
    auto& g=graphics(L);
    g.rect(integer(L,1),integer(L,2),integer(L,3),integer(L,4),ink(L,g,5),fill);
    return 0;
}
template<bool fill> int rounded(lua_State* L) {
    auto& g=graphics(L);
    g.rounded(integer(L,1),integer(L,2),integer(L,3),integer(L,4),integer(L,5),ink(L,g,6),fill);
    return 0;
}
template<bool fill> int oval(lua_State* L) {
    auto& g=graphics(L);
    g.ellipse(integer(L,1),integer(L,2),integer(L,3),integer(L,4),ink(L,g,5),fill);
    return 0;
}
template<bool fill> int circ(lua_State* L) {
    auto& g=graphics(L);
    int x=integer(L,1),y=integer(L,2),r=integer(L,3,4);
    if (r>=0) g.ellipse(x-r,y-r,x+r,y+r,ink(L,g,4),fill);
    return 0;
}
int spr(lua_State* L) {
    int n=integer(L,1),w=integer(L,4,1,8),h=integer(L,5,1,8);
    graphics(L).sprite((n&15)*8,(n>>4)*8,w,h,integer(L,2),integer(L,3),w,h,
                       lua_toboolean(L,6),lua_toboolean(L,7));
    return 0;
}
int sspr(lua_State* L) {
    int w=integer(L,3),h=integer(L,4);
    graphics(L).sprite(integer(L,1),integer(L,2),w,h,integer(L,5),integer(L,6),
                       integer(L,7,w),integer(L,8,h),lua_toboolean(L,9),lua_toboolean(L,10));
    return 0;
}
int tline(lua_State* L) {
    auto& g=graphics(L);
    if (lua_isnoneornil(L,2)) { g.textureBits=std::clamp(integer(L,1,13),0,20); return 0; }
    auto raw=[&](int i,int fallback) {
        if (lua_isnoneornil(L,i)) return int32_t(fallback);
        double n=double(luaL_checknumber(L,i));
        return int32_t(uint32_t(int64_t(std::floor(n*65536))));
    };
    g.tline(integer(L,1),integer(L,2),integer(L,3),integer(L,4),raw(5,0),raw(6,0),
            raw(7,1<<g.textureBits),raw(8,0),integer(L,9));
    return 0;
}
int map(lua_State* L) {
    auto& g=graphics(L);
    g.map(integer(L,1),integer(L,2),integer(L,3),integer(L,4),
          integer(L,5,g.mem.mapWidth()),integer(L,6,g.mem.mapHeight()),integer(L,7));
    return 0;
}
}
void installGraphics(lua_State* L,Graphics& g) {
    static const luaL_Reg methods[]={
        {"camera",camera},{"clip",clip},{"color",color},{"fillp",fillp},
        {"pal",pal},{"palt",palt},{"cls",cls},{"pget",get<false>},{"sget",get<true>},
        {"pset",set<false>},{"sset",set<true>},{"line",line},
        {"rect",rect<false>},{"rectfill",rect<true>},{"rrect",rounded<false>},{"rrectfill",rounded<true>},
        {"oval",oval<false>},{"ovalfill",oval<true>},{"circ",circ<false>},{"circfill",circ<true>},
        {"spr",spr},{"sspr",sspr},{"map",map},{"tline",tline},{nullptr,nullptr}
    };
    for (auto* fn=methods;fn->name;++fn) {
        lua_pushlightuserdata(L,&g);
        if (fn->func==cls) lua_pushvalue(L,-2);
        lua_pushcclosure(L,fn->func,fn->func==cls ? 2 : 1);
        lua_setfield(L,-2,fn->name);
    }
}
}
