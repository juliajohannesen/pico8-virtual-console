#include "Memory.hpp"
#include <algorithm>
#include <cmath>
#include <vector>
#include <lua.h>
#include <lauxlib.h>

namespace p8 {
namespace {
Memory& memory(lua_State* L) {
    return *static_cast<Memory*>(lua_touserdata(L,lua_upvalueindex(1)));
}
int integer(lua_State* L, int index) {
    double n = double(luaL_checknumber(L,index));
    if (!std::isfinite(n)) luaL_error(L,"invalid memory argument");
    return int(std::floor(n>=-65536 && n<65536 ? n : std::fmod(n,65536.0)));
}
int address(lua_State* L, int index) { return uint16_t(integer(L,index)); }
int count(lua_State* L, int index, int limit) {
    return int(std::min(double(limit),std::max(0.0,double(luaL_checknumber(L,index)))));
}

int peek(lua_State* L) {
    int a = address(L,1);
    int n = lua_isnoneornil(L,2) ? 1 : count(L,2,8192);
    luaL_checkstack(L,n,"too many peek results");
    auto& m = memory(L);
    for (int i=0;i<n;++i) lua_pushinteger(L,m.read(a+i));
    return n;
}
int poke(lua_State* L) {
    int a = address(L,1);
    auto& m = memory(L);
    for (int i=2;i<=std::min(8193,lua_gettop(L));++i) m.write(a+i-2,integer(L,i));
    return 0;
}
int peek2(lua_State* L) {
    lua_pushinteger(L,memory(L).read16(address(L,1)));
    return 1;
}
int poke2(lua_State* L) {
    memory(L).write16(address(L,1),integer(L,2));
    return 0;
}
int peek4(lua_State* L) {
    auto& m=memory(L);
    int a=address(L,1);
    lua_pushnumber(L,m.read16(a+2)+uint16_t(m.read16(a))/65536.0);
    return 1;
}
int poke4(lua_State* L) {
    auto& m=memory(L);
    int a=address(L,1);
    double value = double(luaL_checknumber(L,2));
    int whole=integer(L,2);
    m.write16(a,int(std::floor((value-std::floor(value))*65536)));
    m.write16(a+2,whole);
    return 0;
}
int fill(lua_State* L) {
    auto& m=memory(L);
    int a=address(L,1), byte=integer(L,2), n=count(L,3,65536);
    if (a==0x6000 && n==8192) std::fill_n(m.screen(),8192,byte);
    else for (int i=0;i<n;++i) m.write(a+i,byte);
    return 0;
}
int copy(lua_State* L) {
    auto& m=memory(L);
    int dst=address(L,1), src=address(L,2), n=count(L,3,65536);
    // Even disjoint logical addresses can share physical storage.
    std::vector<uint8_t> snapshot(n);
    for (int i=0;i<n;++i) snapshot[i]=m.read(src+i);
    for (int i=0;i<n;++i) m.write(dst+i,snapshot[i]);
    return 0;
}
int reload(lua_State* L) {
    if (lua_toboolean(L,4)) return luaL_error(L,"external cartridge reload is unsupported");
    auto& m=memory(L);
    int dst=lua_isnoneornil(L,1) ? 0 : address(L,1);
    int src=lua_isnoneornil(L,2) ? 0 : address(L,2);
    int n=lua_isnoneornil(L,3) ? 0x4300 : count(L,3,0x4300);
    for (int i=0;i<n && src+i<0x4300;++i) m.write(dst+i,m.rom[src+i]);
    return 0;
}
int mget(lua_State* L) {
    lua_pushinteger(L,memory(L).mget(integer(L,1),integer(L,2)));
    return 1;
}
int mset(lua_State* L) {
    memory(L).mset(integer(L,1),integer(L,2),integer(L,3));
    return 0;
}
int fget(lua_State* L) {
    int flags=memory(L).read(0x3000+(integer(L,1)&255));
    if (lua_isnoneornil(L,2)) lua_pushinteger(L,flags);
    else lua_pushboolean(L,flags & (1<<(integer(L,2)&7)));
    return 1;
}
int fset(lua_State* L) {
    auto& m=memory(L);
    int a=0x3000+(integer(L,1)&255), v=integer(L,2);
    if (lua_isnoneornil(L,3)) m.write(a,v);
    else {
        int mask=1<<(v&7);
        m.write(a,lua_toboolean(L,3) ? m.read(a)|mask : m.read(a)&~mask);
    }
    return 0;
}
}

void installMemory(lua_State* L, Memory& m) {
    static const luaL_Reg methods[] = {
        {"peek",peek},{"poke",poke},{"peek2",peek2},{"poke2",poke2},
        {"peek4",peek4},{"poke4",poke4},{"memset",fill},{"memcpy",copy},
        {"reload",reload},{"fget",fget},{"fset",fset},{"mget",mget},{"mset",mset},
        {nullptr,nullptr}
    };
    lua_pushlightuserdata(L,&m);
    luaL_setfuncs(L,methods,1);
}
}
