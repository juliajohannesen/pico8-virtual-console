#include "Audio.hpp"
#include <new>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

namespace p8 {
namespace {
Audio& audio(lua_State* L) {
    return *static_cast<Audio*>(lua_touserdata(L,lua_upvalueindex(1)));
}
int sfx(lua_State* L) {
    auto& a=audio(L);
    int id=luaL_checkinteger(L,1), channel=luaL_optinteger(L,2,-1);
    int offset=luaL_optinteger(L,3,0), count=luaL_optinteger(L,4,-1);
    a.lock();
    a.mixer.sfx(id,channel,offset,count);
    a.unlock();
    if (id>=0) a.start();
    return 0;
}
int music(lua_State* L) {
    auto& a=audio(L);
    int id=luaL_checkinteger(L,1), fade=luaL_optinteger(L,2,0), mask=luaL_optinteger(L,3,0);
    a.lock();
    a.mixer.music(id,fade,mask);
    a.unlock();
    if (id>=0) a.start();
    return 0;
}
int status(lua_State* L) {
    auto& a=audio(L);
    int id=luaL_checkinteger(L,1);
    a.lock();
    int value=a.mixer.status(id);
    a.unlock();
    lua_pushinteger(L,value);
    return 1;
}
}

void Audio::install(lua_State* L) {
    static const luaL_Reg methods[]={{"music",music},{"sfx",sfx},{"audioStat",status},{nullptr,nullptr}};
    lua_pushlightuserdata(L,this);
    luaI_openlib(L,nullptr,methods,1);
}

void Audio::reset(const uint8_t* rom) {
    lock();
    mixer.~Mixer();
    new (&mixer) Mixer();
    std::copy_n(rom+0x3100,mixer.ram.size(),mixer.ram.begin());
    fractional=0;
    unlock();
}
void Audio::write(int address,uint8_t value) {
    lock();
    mixer.write(address,value);
    unlock();
}
void Audio::silence() {
    lock();
    mixer.music(-1);
    mixer.sfx(-1);
    unlock();
}
// Headless playback advances by exactly one simulation tick.
void Audio::tick(int hz) {
    int16_t samples[735];
    fractional+=rate;
    mixer.render(samples,fractional/hz);
    fractional%=hz;
}
}
