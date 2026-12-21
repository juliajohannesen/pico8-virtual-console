#pragma once
#include "Mixer.hpp"
struct lua_State;
namespace p8 {
// The worker renders from a private mirror. Never call Lua while holding the lock.
struct AudioState {
    Mixer mixer;
    int fractional=0;
};
class Audio : public AudioState {
public:
    virtual ~Audio() = default;
    virtual void lock() {}
    virtual void unlock() {}
    virtual void start() {}
    virtual void tick(int hz);
    void install(lua_State*);
    void reset(const uint8_t* rom);
    void silence();
    void write(int address,uint8_t value);
    void capture(AudioState& out) { lock(); out=*this; unlock(); }
    void restore(const AudioState& in) { lock(); static_cast<AudioState&>(*this)=in; unlock(); }
};
}
