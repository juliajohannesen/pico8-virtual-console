#pragma once
#include "modules/audio/Audio.hpp"
#include <3ds.h>
#include <atomic>

namespace p8 {
enum class Cue { Open, Move, Accept, Back, Dialog, Count };
class AudioDevice final : public Audio {
    static constexpr int frames=384, buffers=3;
    ndspWaveBuf queue[buffers]{};
    int16_t* samples=nullptr;
    ndspWaveBuf cues[int(Cue::Count)]{};
    bool loaded=false, paused=false, replaying=false;
    void loadCues();
    int nextBuffer=0;
    bool attempted=false;
    Thread worker=nullptr;
    LightEvent wake;
    LightLock mutex;
    std::atomic<bool> stopping{false};
    void refill();
    bool openDevice();
public:
    std::atomic<unsigned> underruns{0};
    AudioDevice() { LightLock_Init(&mutex); }
    ~AudioDevice() override;
    void lock() override { LightLock_Lock(&mutex); }
    void unlock() override { LightLock_Unlock(&mutex); }
    void start() override { if (!attempted && !replaying) openDevice(); }
    void tick(int hz) override { if (replaying) Audio::tick(hz); }
    void replay(bool enabled) { replaying=enabled; }
    void discardQueue();
    void pause(bool paused);
    void play(Cue cue);
    bool unavailable() const { return attempted && !samples; }
};
}
