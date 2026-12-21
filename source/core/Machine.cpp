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

int Machine::install(lua_State* L) {
    auto& self = *static_cast<Machine*>(lua_touserdata(L,lua_upvalueindex(1)));
    auto& m = self.memory;
    m.rom.fill(0);
    lua_pushnil(L);
    while (lua_next(L,2)) {
        unsigned a = lua_tointeger(L,-2);
        if (a<m.rom.size()) m.rom[a] = lua_tointeger(L,-1);
        lua_pop(L,1);
    }
    lua_settop(L,1);
    m.reset();
    self.graphics.reset();
    installMemory(L,m);
    self.text.install(L);
    installGraphics(L,self.graphics);
    return 0;
}

Machine::Machine(void (*installAudio)(lua_State*), void (*writeAudio)(int,uint8_t)) : L(luaL_newstate()) {
    if (!L) { error = "Could not allocate Lua state"; return; }
    memory.audioWrite = writeAudio;
    luaL_openlibs(L);
    lua_pushlightuserdata(L,this);
    lua_pushcclosure(L,install,1);
    lua_setglobal(L,"p8native");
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
    return memory.read(address);
}

void Machine::pixels(uint8_t* screen, uint8_t* palette) {
    std::copy_n(memory.screen(),8192,screen);
    for (int i=0;i<16;++i) palette[i] = memory.read(0x5f10+i);
}
}
