#pragma once
#include <cstdint>

struct lua_State;
namespace p8 {
class Math {
    uint32_t state = 1;
public:
    void install(lua_State*);
};
}
