#include "core/Scheduler.hpp"
#include "modules/audio/Audio.hpp"
#include "modules/memory/Memory.hpp"
#include <cassert>
#include <cmath>

int main() {
    for (int hz : {30,60}) {
        p8::Scheduler clock;
        int ticks=0;
        for (int i=0;i<60;++i) {
            clock.advance(1.0/60);
            while (clock.consume(hz)) ++ticks;
        }
        assert(ticks==hz && clock.discarded==0);
        clock.advance(1.5);
        assert(std::abs(clock.discarded-1.4)<1e-6);
        ticks=0;
        while (clock.consume(hz)) ++ticks;
        assert(ticks==hz/10);
    }

    // At 60 Hz the host mixer must alternate 367 and 368 samples per tick.
    p8::Memory mem;
    p8::Audio audio;
    mem.audio=&audio;
    mem.rom[0x3200]=24;
    mem.rom[0x3201]=14;
    mem.rom[0x3241]=1;
    mem.reset();
    audio.reset(mem.rom.data());
    assert(audio.mixer.ram[256]==24);
    mem.write(0x3200,36);
    assert(audio.mixer.ram[256]==36);
    audio.mixer.sfx(0,0);
    audio.tick(60);
    audio.tick(60);
    assert(audio.mixer.voices[0].note==4 && audio.mixer.voices[0].elapsed==3);
    mem.write(0x5f40,1);
    audio.mixer.sfx(0,0);
    audio.tick(30);
    assert(audio.mixer.voices[0].note==2);
    audio.silence();
    assert(audio.mixer.status(46)==-1);
}
