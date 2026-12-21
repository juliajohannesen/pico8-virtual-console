#include "Math.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <lua.h>
#include <lauxlib.h>

namespace p8 {
namespace {
constexpr double scale = 65536;
uint32_t& state(lua_State* L) {
    return *static_cast<uint32_t*>(lua_touserdata(L,lua_upvalueindex(1)));
}
uint32_t seed(double v) {
    double n=std::fmod(std::floor(v*scale),2147483646.);
    return std::isfinite(n) ? uint32_t(n<0 ? n+2147483646. : n)+1 : 1;
}
int randomSeed(lua_State* L) {
    state(L)=seed(double(luaL_checknumber(L,1)));
    return 0;
}
int randomValue(lua_State* L) {
    auto& s=state(L);
    s=uint64_t(s)*16807%2147483647;
    double fraction=s/2147483647.;
    if (lua_istable(L,1)) {
        size_t n=lua_rawlen(L,1);
        if (!n) lua_pushnil(L);
        else lua_rawgeti(L,1,1+int(fraction*n));
    } else {
        double limit=lua_toboolean(L,1) ? double(luaL_checknumber(L,1)) : 1;
        lua_pushnumber(L,std::floor(fraction*limit*scale)/scale);
    }
    return 1;
}
}

void Math::install(lua_State* L) {
    state=seed(std::time(nullptr)+double(std::clock())/CLOCKS_PER_SEC);
    static const luaL_Reg functions[] = {
        {"srand",randomSeed},{"rnd",randomValue},{nullptr,nullptr}
    };
    lua_pushlightuserdata(L,&state);
    luaL_setfuncs(L,functions,1);
}
}
