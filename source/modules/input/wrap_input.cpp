#include "Input.hpp"
#include <lua.h>

namespace p8 {
void Input::reset(unsigned previousMask) {
    *this = Input{};
    previous = previousMask;
}

void Input::advance(unsigned mask, int hz, int delay, int interval) {
    rate = hz;
    ++ticks;
    if (!delay) delay = 15;
    if (!interval) interval = 4;
    held = mask & 63;
    pressed = 0;
    for (unsigned i=0;i<6;++i) {
        unsigned bit = 1u<<i;
        if (!(held&bit)) continue;
        age[i] = (previous&bit) ? age[i]+1 : 0;
        // Delay and interval registers count 30 Hz frames even at 60 Hz.
        uint64_t elapsed = age[i]*30, start = uint64_t(delay)*hz;
        if (!elapsed || (delay!=255 && elapsed>=start && (elapsed-start)%(interval*hz)==0))
            pressed |= bit;
    }
    previous = held;
}

void Input::install(lua_State* L) {
    auto button = [](lua_State* L) {
        unsigned bits = *static_cast<unsigned*>(lua_touserdata(L,lua_upvalueindex(1)));
        if (!lua_toboolean(L,1)) lua_pushinteger(L,bits);
        else {
            double n = double(lua_tonumber(L,1));
            // The console has one controller; players 1..7 never press anything.
            if (double(lua_tonumber(L,2))>=1) bits = 0;
            lua_pushboolean(L,lua_type(L,1)==LUA_TNUMBER && n>=0 && n<6 &&
                              n==int(n) && (bits&(1u<<int(n))));
        }
        return 1;
    };
    lua_pushlightuserdata(L,&held);
    lua_pushcclosure(L,button,1);
    lua_setfield(L,-2,"btn");
    lua_pushlightuserdata(L,&pressed);
    lua_pushcclosure(L,button,1);
    lua_setfield(L,-2,"btnp");
    lua_pushlightuserdata(L,this);
    lua_pushcclosure(L,[](lua_State* L) {
        auto& input = *static_cast<Input*>(lua_touserdata(L,lua_upvalueindex(1)));
        lua_pushnumber(L,double(input.ticks)/input.rate);
        return 1;
    },1);
    lua_pushvalue(L,-1);
    lua_setfield(L,-3,"time");
    lua_setfield(L,-2,"t");
}
}
