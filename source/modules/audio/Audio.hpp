#pragma once
#include "audio/mixer.hpp"
struct lua_State;
namespace p8 {
// The worker renders from a private mirror. Never call Lua while holding the lock.
class Audio {
public:
    Mixer mixer;
    virtual ~Audio() = default;
    virtual void lock() {}
    virtual void unlock() {}
    virtual void start() {}
    virtual void tick(int hz);
    void install(lua_State*);
    void reset(const uint8_t* rom);
    void silence();
    void write(int address,uint8_t value);
private:
    int fractional = 0;
};
}
