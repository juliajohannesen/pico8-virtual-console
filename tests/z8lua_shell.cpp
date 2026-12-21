#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>

namespace {
int floorFn(lua_State* L) { lua_pushnumber(L, std::floor((double)luaL_checknumber(L, 1))); return 1; }
int ceilFn(lua_State* L) { lua_pushnumber(L, std::ceil((double)luaL_checknumber(L, 1))); return 1; }
int absFn(lua_State* L) { lua_pushnumber(L, std::fabs((double)luaL_checknumber(L, 1))); return 1; }
int sqrtFn(lua_State* L) { lua_pushnumber(L, std::sqrt((double)luaL_checknumber(L, 1))); return 1; }
int sinFn(lua_State* L) { lua_pushnumber(L, std::sin((double)luaL_checknumber(L, 1))); return 1; }
int cosFn(lua_State* L) { lua_pushnumber(L, std::cos((double)luaL_checknumber(L, 1))); return 1; }
int atan2Fn(lua_State* L) { lua_pushnumber(L, std::atan2((double)luaL_checknumber(L, 1), (double)luaL_checknumber(L, 2))); return 1; }
int minFn(lua_State* L) {
    int n = lua_gettop(L);
    double result = (double)luaL_checknumber(L, 1);
    for (int i = 2; i <= n; ++i) result = std::min(result, (double)luaL_checknumber(L, i));
    lua_pushnumber(L, result);
    return 1;
}
int maxFn(lua_State* L) {
    int n = lua_gettop(L);
    double result = (double)luaL_checknumber(L, 1);
    for (int i = 2; i <= n; ++i) result = std::max(result, (double)luaL_checknumber(L, i));
    lua_pushnumber(L, result);
    return 1;
}

void installMath(lua_State* L) {
    static const luaL_Reg funcs[] = {
        {"floor", floorFn}, {"ceil", ceilFn}, {"abs", absFn}, {"sqrt", sqrtFn},
        {"sin", sinFn}, {"cos", cosFn}, {"atan2", atan2Fn}, {"min", minFn}, {"max", maxFn},
        {nullptr, nullptr}
    };
    lua_newtable(L);
    luaL_setfuncs(L, funcs, 0);
    lua_pushnumber(L, 3.14159265358979323846);
    lua_setfield(L, -2, "pi");
    lua_setglobal(L, "math");
}

void openLibrary(lua_State* L, const char* name, lua_CFunction fn) {
    luaL_requiref(L, name, fn, 1);
    lua_pop(L, 1);
}
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s script.lua [args...]\n", argv[0]);
        return 2;
    }
    lua_State* L = luaL_newstate();
    if (!L) return 2;
    luaL_openlibs(L);
    openLibrary(L, "os", luaopen_os);
    openLibrary(L, "io", luaopen_io);
    openLibrary(L, "package", luaopen_package);
    installMath(L);
    lua_getglobal(L, "table");
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "unpack");
        lua_setglobal(L, "unpack");
    }
    lua_pop(L, 1);

    lua_createtable(L, argc - 1, 0);
    for (int i = 1; i < argc; ++i) {
        lua_pushstring(L, argv[i]);
        lua_rawseti(L, -2, i - 1);
    }
    lua_setglobal(L, "arg");

    if (luaL_loadfile(L, argv[1]) != 0) {
        std::fprintf(stderr, "%s\n", lua_tostring(L, -1));
        lua_close(L);
        return 1;
    }
    int status = lua_pcall(L, 0, 0, 0);
    if (status != 0) {
        const char* message = lua_tostring(L, -1);
        std::fprintf(stderr, "%s\n", message ? message : "unknown Lua error");
    }
    lua_close(L);
    return status == 0 ? 0 : 1;
}
