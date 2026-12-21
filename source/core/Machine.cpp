#include "Machine.hpp"
#include <algorithm>
#include <chrono>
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
int seconds(lua_State* L) {
#ifdef __3DS__
    lua_pushnumber(L, double(svcGetSystemTick()) / SYSCLOCK_ARM11);
#else
    using namespace std::chrono;
    lua_pushnumber(L, duration<double>(steady_clock::now().time_since_epoch()).count());
#endif
    return 1;
}

// Trusted adapter for the existing Lua modules. Never pass host globals
// into the cartridge environment built by pico.lua.
constexpr char bootstrap[] = R"lua(
local dir, path, original, seed, clock = ...
package.path = dir.."/?.lua"
local diagnostics = require("diagnostics")
local loadcart = require("pico")
local function read(file)
    local f = assert(io.open(file, "rb"))
    local text, err = f:read("*a")
    f:close()
    return assert(text, err)
end
local text = read(path)
local name, source = path:match("[^/]+$"), text
if original ~= "" then
    name, source = read(original):match("^([^\n]+)\n(.*)$")
    assert(name, "invalid source map")
end
local function describe(err)
    if type(err) ~= "table" then err = diagnostics.capture(err) end
    return table.concat(diagnostics.format(err,name,source),"\n")
end
local ok,cart = xpcall(function()
    return loadcart(text, "game.p8", p8audio, diagnostics.capture, seed)
end,describe)
if not ok then error(cart,0) end
cart.profile = {clock=clock, ticks=0, draws=0, skips=0, update=0, draw=0}
return describe,cart
)lua";

// Keep the error handler and live cartridge rooted on the main stack.
constexpr int handler = 1, cart = 2;
double number(lua_State* L, int table, const char* key) {
    lua_getfield(L,table,key);
    double value = lua_tonumber(L,-1);
    lua_pop(L,1);
    return value;
}
}

Machine::Machine(void (*installAudio)(lua_State*)) : L(luaL_newstate()) {
    if (!L) { error = "Could not allocate Lua state"; return; }
    luaL_openlibs(L);
    if (installAudio) installAudio(L);
}

Machine::~Machine() {
    if (L) lua_close(L);
}

bool Machine::check(int status) {
    if (status == 0) return true;
    const char* message = lua_tostring(L,-1);
    error = message ? message : "Unknown Lua error";
    lua_pop(L,1);
    return false;
}

bool Machine::load(const std::string& dir, const std::string& path,
                   const std::string& original, int seed) {
    if (!L) return false;
    lua_settop(L,0);
    error.clear();
    stopped.clear();
    updateSeconds = drawSeconds = 0;
    if (!check(luaL_loadbuffer(L,bootstrap,sizeof(bootstrap)-1,"@bootstrap"))) return false;
    lua_pushstring(L,dir.c_str());
    lua_pushstring(L,path.c_str());
    lua_pushstring(L,original.c_str());
    if (seed) lua_pushinteger(L,seed);
    else lua_pushnil(L);
    lua_pushcfunction(L,seconds);
    return check(lua_pcall(L,5,2,0));
}

bool Machine::step(unsigned mask) {
    if (!error.empty()) return false;
    lua_getfield(L,cart,"step");
    lua_createtable(L,5,1);
    for (int i=0; i<6; ++i) {
        lua_pushboolean(L,(mask >> i) & 1);
        lua_rawseti(L,-2,i);
    }
    if (!check(lua_pcall(L,1,0,handler))) return false;
    lua_getfield(L,cart,"profile");
    updateSeconds = number(L,-1,"update");
    drawSeconds = number(L,-1,"draw");
    lua_pop(L,1);
    lua_getfield(L,cart,"stopped");
    const char* message = lua_tostring(L,-1);
    stopped = message ? message : "";
    lua_pop(L,1);
    return true;
}

int Machine::hz() const {
    return L && lua_gettop(L)>=cart ? int(number(L,cart,"hz")) : 30;
}

int Machine::memoryKiB() const {
    return L ? lua_gc(L,LUA_GCCOUNT,0) : 0;
}

uint8_t Machine::peek(unsigned address) {
    lua_getfield(L,cart,"peek");
    lua_pushinteger(L,address);
    lua_call(L,1,1);
    auto value = uint8_t(lua_tointeger(L,-1));
    lua_pop(L,1);
    return value;
}

void Machine::pixels(uint8_t* screen, uint8_t* palette) {
    std::fill_n(screen,8192,uint8_t(number(L,cart,"background")));
    lua_getfield(L,cart,"video");
    lua_pushnil(L);
    while (lua_next(L,-2)) {
        int index = lua_tointeger(L,-2);
        if (index>=1 && index<=8192) screen[index-1] = lua_tointeger(L,-1);
        lua_pop(L,1);
    }
    lua_pop(L,1);
    lua_getfield(L,cart,"display");
    for (int i=0;i<16;++i) {
        lua_rawgeti(L,-1,i);
        palette[i] = lua_tointeger(L,-1);
        lua_pop(L,1);
    }
    lua_pop(L,1);
}
}
