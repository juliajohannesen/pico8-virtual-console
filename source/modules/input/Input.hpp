#pragma once
#include <cstdint>

struct lua_State;
namespace p8 {
class Input {
    unsigned held = 0, pressed = 0, previous = 0;
    uint64_t age[6]{}, ticks = 0;
    int rate = 30;
public:
    void install(lua_State*);
    void reset(unsigned previousMask);
    void advance(unsigned mask, int hz, int delay, int interval);
};
}
