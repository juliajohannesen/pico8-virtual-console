#include "Display.hpp"
#include "core/Machine.hpp"
#include "core/Scheduler.hpp"
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
#include "audio/ndsp.hpp"
#include <cstdio>
#include <cstring>
#include <memory>

namespace {
double now() { return double(svcGetSystemTick()) / SYSCLOCK_ARM11; }

unsigned buttons(u32 keys) {
    constexpr u32 bits[] = {KEY_LEFT,KEY_RIGHT,KEY_UP,KEY_DOWN,KEY_B,KEY_A};
    unsigned mask = 0;
    for (int i=0;i<6;++i) if (keys&bits[i]) mask |= 1u<<i;
    return mask;
}

void run() {
    auto display = std::make_unique<p8::Display>();
    auto machine = std::make_unique<p8::Machine>(p8::install,[](int a,uint8_t value) {
        LightLock_Lock(&p8::lock);
        p8::mixer.write(a,value);
        LightLock_Unlock(&p8::lock);
    });
    if (!display->init()) machine->error = "Display initialization failed";
    else machine->load("romfs:/game","romfs:/game/game.p8","romfs:/game/game.src");
    bool stats = false, refresh = true, first = true;
    unsigned taps = 0, ticks = 0, uploads = 0, frames = 0, scroll = 0;
    double last = now(), start = last, update = 0, draw = 0, upload = 0, wait = 0;
    p8::Scheduler timer;
    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        if (down & KEY_START) break;
        if (!machine->error.empty()) {
            if (refresh) p8::shutdown();
            if ((down&KEY_UP) && scroll) --scroll;
            if (down&KEY_DOWN) ++scroll;
            if (refresh || (down&(KEY_UP|KEY_DOWN))) {
                consoleClear();
                const char* message = machine->error.c_str();
                for (unsigned i=0; i<scroll; ++i) {
                    const char* next = std::strchr(message,'\n');
                    if (!next || !next[1]) { scroll=i; break; }
                    message=next+1;
                }
                std::printf("CART ERROR\n\n%.880s\n\nUp/down: scroll    START: exit",message);
                refresh = false;
            }
            gspWaitForVBlank();
            continue;
        }
        if (down&KEY_Y) { stats = !stats; refresh = true; }
        taps |= buttons(down);
        double current = now();
        timer.advance(current-last);
        last = current;
        bool changed = first;
        first = false;
        while (machine->stopped.empty() && timer.consume(machine->hz())) {
            if (!machine->step(taps | buttons(hidKeysHeld()))) { refresh=true; break; }
            taps = 0;
            ++ticks;
            changed = true;
            if (!machine->stopped.empty()) refresh=true;
        }
        if (!machine->error.empty()) continue;
        double begin = now();
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        wait += now()-begin;
        if (changed) {
            begin = now();
            display->upload(*machine);
            upload += now()-begin;
            ++uploads;
        }
        display->present();
        ++frames;
        double elapsed = current-start;
        if (refresh || elapsed>=1) {
            consoleClear();
            if (!machine->stopped.empty()) std::printf("Stopped\n%.800s\n",machine->stopped.c_str());
            else if (stats && elapsed>0) {
                std::printf("Target %d Hz   Ticks %.1f/s\nUploads %.1f/s\n"
                    "Update %.2f ms    Draw %.2f ms\nUpload %.2f ms    Wait %.2f ms\n"
                    "Discarded %.1f ms\nLua %d KiB   Underruns %u\n",
                    machine->hz(),ticks/elapsed,uploads/elapsed,
                    (machine->updateSeconds-update)*1000/std::max(1u,ticks),
                    (machine->drawSeconds-draw)*1000/std::max(1u,ticks),
                    upload*1000/std::max(1u,uploads),wait*1000/frames,timer.discarded*1000,
                    machine->memoryKiB(),unsigned(p8::underruns.load()));
            } else std::printf("PICO-8 Virtual Console\n\nD-pad: move   B: O   A: X\n");
            if (p8::attempted && !p8::samples) std::printf("Audio unavailable: check dspfirm.cdc\n");
            std::printf("\nY: stats    START: exit");
            refresh=false;
            start=current;
            ticks=uploads=frames=0;
            upload=wait=timer.discarded=0;
            update=machine->updateSeconds;
            draw=machine->drawSeconds;
        }
    }
    p8::shutdown();
}
}

int main() {
    osSetSpeedupEnable(true);
    gfxInitDefault();
    consoleInit(GFX_BOTTOM,nullptr);
    if (R_SUCCEEDED(romfsInit())) {
        run();
        romfsExit();
    } else {
        std::printf("Cannot mount RomFS. START: exit");
        while (aptMainLoop()) {
            hidScanInput();
            if (hidKeysDown()&KEY_START) break;
            gspWaitForVBlank();
        }
    }
    gfxExit();
}
