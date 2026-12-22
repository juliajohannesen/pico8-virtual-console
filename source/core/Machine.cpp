#include "Machine.hpp"
#include <chrono>
#include <ctime>
#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>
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
    : headless(device ? nullptr : new Audio), audio(device ? *device : *headless), L(lua_newstate(LuaHeap::allocate,&heap)) {
    if (!L) { error="Could not allocate Lua state"; return; }
    luaL_openlibs(L);
    luaL_requiref(L,"os",luaopen_os,1);
    lua_pop(L,1);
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
    pauseRequested=exitRequested=false;
    environment=dir;
    saves.clear();
    return cartridge.load(path,original,memory,error) && boot(0);
}

bool Machine::boot(unsigned mask) {
    if (restart) {
        lua_getfield(L,control,"restart");
        lua_replace(L,1);
        lua_settop(L,1);
    } else lua_pushliteral(L,"");
    restart=flipped=false;
    rateHz=30;
    saves.close();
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
    saves.install(L);
    lua_pushlightuserdata(L,this);
    lua_pushcclosure(L,[](lua_State* L) {
        auto& machine=*static_cast<Machine*>(lua_touserdata(L,lua_upvalueindex(1)));
        (lua_toboolean(L,1) ? machine.exitRequested : machine.pauseRequested)=true;
        return 0;
    },1);
    lua_setfield(L,-2,"request");
    input.install(L);
    audio.install(L);
    math.install(L);
    if (seed) lua_pushnumber(L,seed); else lua_pushnil(L);
    if (!check(lua_pcall(L,6,3,0))) return false;
    text.install(L);

    lua_getfield(L,api,"cls");
    if (!check(lua_pcall(L,0,0,handler))) return false;
    if (!check(luaL_loadbuffer(L,cartridge.code.data(),cartridge.code.size(),"@game.p8"))) return false;
    lua_pushvalue(L,api);
    if (!lua_setupvalue(L,-2,1)) { error="Cannot set cartridge environment"; lua_pop(L,1); return false; }
    phase=Phase::Main;
    return resume() && (interrupted() || enter(Phase::Init));
}

// Runs the function on top of the stack, or nil to continue after flip().
bool Machine::resume() {
    flipped=false;
    lua_getfield(L,control,"run");
    lua_insert(L,-2);
    if (!check(lua_pcall(L,1,1,0))) return false;
    if (restart || !stopped.empty()) return true;
    flipped=!lua_toboolean(L,-1);
    lua_pop(L,1);
    return true;
}

bool Machine::enter(Phase next) {
    phase=next;
    if (next==Phase::Init) {
        lua_getfield(L,api,"_update60");
        if (lua_toboolean(L,-1)) rateHz=60;
        lua_pop(L,1);
        lua_pushinteger(L,rateHz);
        lua_setfield(L,control,"hz");
    }
    lua_getfield(L,api,next==Phase::Init ? "_init" : next==Phase::Draw ? "_draw" :
                       rateHz==60 ? "_update60" : "_update");
    if (lua_isnil(L,-1)) { lua_pop(L,1); return true; }
    return resume();
}

bool Machine::step(unsigned mask) {
    pauseRequested=exitRequested=false;
    if (!error.empty()) return false;
    if (restart) return boot(mask);
    if (!stopped.empty()) return true;
    input.advance(mask,rateHz,memory.read(0x5f5c),memory.read(0x5f5d));
    lua_pushnumber(L,double(std::clock())/CLOCKS_PER_SEC);
    lua_setfield(L,control,"started");
    double begin=seconds();
    auto lap=[&](double& total) {
        double now=seconds();
        total+=now-begin;
        begin=now;
    };
    bool ok;
    if (flipped) {
        lua_pushnil(L);
        ok=resume();
        if (ok && !interrupted() && phase==Phase::Main) ok=enter(Phase::Init);
    } else ok=enter(Phase::Update);
    // Drawing follows an update in the same frame, however long it took.
    if (ok && !interrupted() && phase==Phase::Update) {
        lap(updateSeconds);
        ok=enter(Phase::Draw);
    }
    lap(phase==Phase::Draw ? drawSeconds : updateSeconds);
    if (!ok) return false;
    audio.tick(rateHz);
    return true;
}

static uint64_t fingerprint(const void* data,size_t size,uint64_t hash=14695981039346656037ull) {
    auto bytes=static_cast<const uint8_t*>(data);
    while (size--) hash=(hash^*bytes++)*1099511628211ull;
    return hash;
}
uint64_t Machine::cartridgeId() const {
    return fingerprint(memory.rom.data(),memory.rom.size(),
                       fingerprint(cartridge.code.data(),cartridge.code.size()));
}
uint64_t Machine::ramId() const {
    return fingerprint(memory.bytes().data(),memory.bytes().size());
}

void Machine::forget() {
    heap.clear();
    snapshot.reset();
}

bool Machine::checkpoint() {
    if (!L || !error.empty() || !stopped.empty()) return false;
    auto saved=std::unique_ptr<Snapshot>(new(std::nothrow) Snapshot(memory));
    if (!saved || !heap.save()) return false;
    saved->cart=cartridgeId();
    saved->ram=memory.bytes();
    audio.capture(saved->audio);
    saved->saves.restore(saves);
    saved->input=input;
    saved->math=math;
    std::copy_n(graphics.secondary,16,saved->secondary);
    saved->connected=graphics.connected;
    saved->x=graphics.lastX;
    saved->y=graphics.lastY;
    saved->textureBits=graphics.textureBits;
    saved->margin=text.margin;
    saved->seed=seed;
    saved->hz=rateHz;
    saved->restart=restart;
    saved->flipped=flipped;
    saved->phase=phase;
    snapshot=std::move(saved);
    return true;
}

bool Machine::rewind() {
    if (!snapshot || snapshot->cart!=cartridgeId()) return false;
    auto& saved=*snapshot;
    heap.restore();
    memory.restore(saved.ram);
    audio.restore(saved.audio);
    saves.restore(saved.saves);
    input=saved.input;
    math=saved.math;
    std::copy_n(saved.secondary,16,graphics.secondary);
    graphics.connected=saved.connected;
    graphics.lastX=saved.x;
    graphics.lastY=saved.y;
    graphics.textureBits=saved.textureBits;
    text.margin=saved.margin;
    seed=saved.seed;
    rateHz=saved.hz;
    restart=saved.restart;
    flipped=saved.flipped;
    phase=saved.phase;
    stopped.clear();
    error.clear();
    return true;
}

int Machine::memoryKiB() const {
    return L ? lua_gc(L,LUA_GCCOUNT,0) : 0;
}
}
