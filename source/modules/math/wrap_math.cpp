#include "Math.hpp"
#include <algorithm>
#include <cmath>
#include <ctime>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

namespace p8 {
namespace {
constexpr double scale = 65536, tau = 6.283185307179586;
double sine(double turns) {
    double t = turns-std::floor(turns);
    return t==0 || t==.5 ? 0 : -std::sin(t*tau);
}
int atanTurns(lua_State* L) {
    double dx=luaL_checknumber(L,1), dy=luaL_checknumber(L,2);
    double t = dx==0 && dy==0 ? 0 : std::atan2(-dy,dx)/tau;
    lua_pushnumber(L,t-std::floor(t));
    return 1;
}
int median(lua_State* L) {
    double a=luaL_checknumber(L,1), b=luaL_checknumber(L,2), c=luaL_checknumber(L,3);
    lua_pushnumber(L,std::clamp(c,std::min(a,b),std::max(a,b)));
    return 1;
}
uint32_t& state(lua_State* L) {
    return *static_cast<uint32_t*>(lua_touserdata(L,lua_upvalueindex(1)));
}
uint32_t seed(double v) {
    double n=std::fmod(std::floor(v*scale),2147483646.);
    return std::isfinite(n) ? uint32_t(n<0 ? n+2147483646. : n)+1 : 1;
}
int randomSeed(lua_State* L) {
    state(L)=seed(luaL_checknumber(L,1));
    return 0;
}
int randomValue(lua_State* L) {
    auto& s=state(L);
    s=uint64_t(s)*16807%2147483647;
    double fraction=s/2147483647.;
    if (lua_istable(L,1)) {
        size_t n=lua_objlen(L,1);
        if (!n) lua_pushnil(L);
        else lua_rawgeti(L,1,1+int(fraction*n));
    } else {
        double limit=lua_toboolean(L,1) ? luaL_checknumber(L,1) : 1;
        lua_pushnumber(L,std::floor(fraction*limit*scale)/scale);
    }
    return 1;
}

// Operators work on the two's-complement 16.16 representation.
uint32_t raw(double v) {
    double n=std::fmod(std::floor(v*scale),4294967296.);
    return std::isfinite(n) ? uint32_t(int64_t(n)) : 0;
}
enum Op { And, Or, Xor, Not, Left, Right, Logical, RollLeft, RollRight };
constexpr const char* names[]={"band","bor","bxor","bnot","shl","shr","lshr","rotl","rotr"};
int bits(lua_State* L) {
    auto op=Op(lua_tointeger(L,lua_upvalueindex(1)));
    bool strict=lua_toboolean(L,lua_upvalueindex(2));
    auto operand=[&](int i) {
        if (lua_type(L,i)==LUA_TNUMBER) return lua_tonumber(L,i);
        if (strict) luaL_error(L,"numeric operand required for %s",names[op]);
        return 0.;
    };
    uint32_t x=raw(operand(1));
    double y=op==Not ? 0 : operand(2);
    switch (op) {
    case And: x &= raw(y); break;
    case Or: x |= raw(y); break;
    case Xor: x ^= raw(y); break;
    case Not: x = ~x; break;
    case RollLeft: case RollRight: {
        unsigned n=std::isfinite(y) ? unsigned(int(std::fmod(std::floor(y),32.)))&31 : 0;
        if (op==RollRight) n=(32-n)&31;
        if (n) x=(x<<n)|(x>>(32-n));
        break;
    }
    default: {
        int n=std::isfinite(y) ? int(std::clamp(std::floor(y),-32.,32.)) : 0;
        if (op!=Left) n=-n;
        if (n>=0) x=n==32 ? 0 : x<<n;
        else {
            bool sign=op!=Logical && (x>>31);
            x=n==-32 ? 0 : x>>(-n);
            if (sign) x |= UINT32_MAX<<(32+n);
        }
    }
    }
    lua_pushnumber(L,(x>=0x80000000u ? x-4294967296. : double(x))/scale);
    return 1;
}
}

void Math::install(lua_State* L) {
    state=seed(std::time(nullptr)+double(std::clock())/CLOCKS_PER_SEC);
    // Reuse the interpreter's native implementations of standard functions.
    lua_getglobal(L,"math");
    for (auto name : {"ceil","min","max","abs","floor"}) {
        lua_getfield(L,-1,name);
        lua_setfield(L,-3,name[0]=='f' ? "flr" : name);
    }
    lua_pop(L,1);
    static const luaL_Reg functions[] = {
        {"sin",[](lua_State* L){ lua_pushnumber(L,sine(luaL_checknumber(L,1))); return 1; }},
        {"cos",[](lua_State* L){ lua_pushnumber(L,sine(luaL_checknumber(L,1)-.25)); return 1; }},
        {"sqrt",[](lua_State* L){ lua_pushnumber(L,std::sqrt(std::max(0.,luaL_checknumber(L,1)))); return 1; }},
        {"sgn",[](lua_State* L){ lua_pushinteger(L,luaL_checknumber(L,1)<0 ? -1 : 1); return 1; }},
        {"mid",median},{"atan2",atanTurns},{"srand",randomSeed},{"rnd",randomValue},
        {nullptr,nullptr}
    };
    lua_pushlightuserdata(L,&state);
    luaI_openlib(L,nullptr,functions,1);
    // Direct calls coerce non-numbers to zero. Transpiled operators are strict.
    lua_newtable(L);
    for (int op=And;op<=RollRight;++op) {
        for (int strict=0;strict<=1;++strict) {
            lua_pushinteger(L,op);
            lua_pushboolean(L,strict);
            lua_pushcclosure(L,bits,2);
            lua_setfield(L,strict ? -2 : -3,names[op]);
        }
    }
    lua_setfield(L,-2,"__p8bits");
}
}
