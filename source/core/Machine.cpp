#include "Machine.hpp"
#include <chrono>
#include <ctime>
extern "C" {
#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>
}
#ifdef __3DS__
#include <3ds.h>
#endif

namespace p8 {
namespace {
double seconds() {
#ifdef __3DS__
    return double(svcGetSystemTick()) / SYSCLOCK_ARM11;
#else
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
#endif
}

// Values returned by the trusted bootstrap stay rooted on the main stack.
constexpr int handler=1, control=2, api=3;
}

Machine::Machine(Audio* device)
    : headless(device ? nullptr : new Audio), audio(device ? *device : *headless), L(luaL_newstate()) {
    if (!L) { error="Could not allocate Lua state"; return; }
    luaL_openlibs(L);
    memory.audio=&audio;
}
Machine::~Machine() { if (L) lua_close(L); }

bool Machine::check(int status) {
    if (!status) return true;
    audio.silence();
    if (lua_gettop(L)>api && lua_rawequal(L,-1,control)) {
        lua_pop(L,1);
        lua_getfield(L,control,"stopped");
        const char* message=lua_tostring(L,-1);
        if (message) stopped=*message ? message : "Stopped";
        else restart=true;
        lua_pop(L,1);
        return true;
    }
    const char* message=lua_tostring(L,-1);
    error=message ? message : "Unknown Lua error";
    lua_pop(L,1);
    return false;
}

bool Machine::load(const std::string& dir,const std::string& path,
                   const std::string& original,int initialSeed) {
    if (!L) return false;
    lua_settop(L,0);
    audio.silence();
    error.clear();
    stopped.clear();
    restart=false;
    seed=initialSeed;
    updateSeconds=drawSeconds=0;
    environment=dir;
    return cartridge.load(path,original,memory,error) && boot(0);
}

bool Machine::boot(unsigned mask) {
    if (restart) {
        lua_getfield(L,control,"restart");
        lua_replace(L,1);
        lua_settop(L,1);
    } else lua_pushliteral(L,"");
    restart=false;
    rateHz=30;
    memory.reset();
    graphics.reset();
    input.reset(mask);
    audio.reset(memory.rom.data());

    if (!check(luaL_loadfile(L,(environment+"/environment.lua").c_str()))) return false;
    lua_insert(L,1);
    lua_pushstring(L,environment.c_str());
    lua_pushstring(L,cartridge.name.c_str());
    lua_pushlstring(L,cartridge.source.data(),cartridge.source.size());
    lua_pushvalue(L,2);
    lua_remove(L,2);
    lua_createtable(L,0,128);
    installMemory(L,memory);
    installGraphics(L,graphics);
    input.install(L);
    audio.install(L);
    math.install(L);
    if (seed) lua_pushinteger(L,seed); else lua_pushnil(L);
    if (!check(lua_pcall(L,6,3,0))) return false;
    text.install(L);

    if (!call("cls")) return false;
    if (!check(luaL_loadbuffer(L,cartridge.code.data(),cartridge.code.size(),"@game.p8"))) return false;
    lua_pushvalue(L,api);
    lua_setfenv(L,-2);
    if (!check(lua_pcall(L,0,0,handler)) || restart || !stopped.empty()) return error.empty();
    lua_getfield(L,api,"_update60");
    if (lua_toboolean(L,-1)) rateHz=60;
    lua_pop(L,1);
    lua_pushinteger(L,rateHz);
    lua_setfield(L,control,"hz");
    return call("_init");
}

bool Machine::call(const char* callback) {
    lua_getfield(L,api,callback);
    if (lua_isnil(L,-1)) { lua_pop(L,1); return true; }
    return check(lua_pcall(L,0,0,handler));
}

bool Machine::step(unsigned mask) {
    if (!error.empty()) return false;
    if (restart) return boot(mask);
    if (!stopped.empty()) return true;
    input.advance(mask,rateHz,memory.read(0x5f5c),memory.read(0x5f5d));
    lua_pushnumber(L,double(std::clock())/CLOCKS_PER_SEC);
    lua_setfield(L,control,"started");
    double begin=seconds();
    if (!call(rateHz==60 ? "_update60" : "_update")) return false;
    double mid=seconds();
    updateSeconds+=mid-begin;
    if (!restart && stopped.empty() && !call("_draw")) return false;
    drawSeconds+=seconds()-mid;
    audio.tick(rateHz);
    return true;
}

int Machine::memoryKiB() const {
    return L ? lua_gc(L,LUA_GCCOUNT,0) : 0;
}
}
