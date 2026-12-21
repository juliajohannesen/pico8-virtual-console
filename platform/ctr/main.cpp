#include "Display.hpp"
#include "core/Machine.hpp"
#include "core/Scheduler.hpp"
#include "AudioDevice.hpp"
#include <cstdio>
#include <cstring>
#include <memory>

namespace {
double now() { return double(svcGetSystemTick()) / SYSCLOCK_ARM11; }

constexpr unsigned buttons(u32 keys) {
    constexpr u32 bits[] = {KEY_LEFT,KEY_RIGHT,KEY_UP,KEY_DOWN,KEY_B,KEY_A};
    unsigned mask = 0;
    for (int i=0;i<6;++i) if (keys&bits[i]) mask |= 1u<<i;
    return mask;
}

// libctru's directional keys combine the D-pad and Circle Pad.
static_assert(buttons(KEY_CPAD_LEFT) == 1 && buttons(KEY_DLEFT) == 1);
static_assert(buttons(KEY_CPAD_RIGHT) == 2 && buttons(KEY_DRIGHT) == 2);
static_assert(buttons(KEY_CPAD_UP) == 4 && buttons(KEY_DUP) == 4);
static_assert(buttons(KEY_CPAD_DOWN) == 8 && buttons(KEY_DDOWN) == 8);
static_assert(buttons(KEY_CPAD_UP | KEY_CPAD_RIGHT) == 6);

void run() {
    auto display = std::make_unique<p8::Display>();
    auto audio = std::make_unique<p8::AudioDevice>();
    auto machine = std::make_unique<p8::Machine>(audio.get());
    if (!display->init()) machine->error = "Display initialization failed";
    else machine->load("romfs:/game","romfs:/game/game.p8","romfs:/game/game.src");
    bool stats = false, refresh = true, first = true, console = false;
    using p8::Menu;
    Menu menu=Menu::Play;
    using p8::Action;
    using p8::Cue;
    p8::MenuInput input;
    bool closing=false, restart=false;
    double fadeStart=0;
    float fadeFrom=1;
    u32 consumed=0;
    unsigned taps = 0, ticks = 0, uploads = 0, frames = 0, scroll = 0;
    double last = now(), start = last, update = 0, draw = 0, upload = 0, wait = 0;
    p8::Scheduler timer;
    float opacity=1;
    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        if (down & KEY_START) break;
        if (!machine->error.empty() || (!first && !machine->stopped.empty())) {
            if (!console) {
                consoleInit(GFX_BOTTOM,nullptr);
                console = true;
                refresh = true;
            }
            bool failed = !machine->error.empty();
            if ((down&KEY_UP) && scroll) --scroll;
            if (down&KEY_DOWN) ++scroll;
            if (refresh || (down&(KEY_UP|KEY_DOWN))) {
                consoleClear();
                const char* message = (failed ? machine->error : machine->stopped).c_str();
                for (unsigned i=0; i<scroll; ++i) {
                    const char* next = std::strchr(message,'\n');
                    if (!next || !next[1]) { scroll=i; break; }
                    message=next+1;
                }
                std::printf("%s\n\n%.880s\n\nUp/down: scroll    START: exit",failed ? "CART ERROR" : "Stopped",message);
                refresh = false;
            }
            gspWaitForVBlank();
            continue;
        }
        u32 held=hidKeysHeld();
        consumed &= held;
        if (menu==Menu::Play && (down & KEY_TOUCH) && !first) {
            menu=Menu::Pause;
            input={};
            taps=0;
            last=now();
            audio->pause(true);
            audio->play(Cue::Open);
            fadeStart=now();
            opacity=0;
            refresh=true;
        } else if (menu!=Menu::Play && !closing) {
            touchPosition touch{};
            if (held & KEY_TOUCH) hidTouchRead(&touch);
            auto before=input.focus;
            Action action=input.update(menu,buttons(down),down&KEY_A,held&KEY_A,
                                       down&KEY_B,down&KEY_TOUCH,held&KEY_TOUCH,
                                       p8::hit(menu,touch.px,touch.py));
            if (action==Action::Resume || action==Action::Confirm) {
                restart=action==Action::Confirm;
                closing=true;
                fadeStart=now();
                fadeFrom=opacity;
                audio->play(restart ? Cue::Accept : Cue::Back);
            } else if (action==Action::Reset) {
                menu=Menu::ConfirmReset;
                input.focus={Action::Cancel};
                audio->play(Cue::Dialog);
            } else if (action==Action::Cancel) {
                menu=Menu::Pause;
                input.focus={Action::Reset};
                audio->play(Cue::Back);
            } else if (before.selected!=input.focus.selected) {
                audio->play(Cue::Move);
            }
            refresh |= before!=input.focus || action!=Action::None;
        }
        if (menu!=Menu::Play) {
            if (refresh || opacity<1 || closing) {
                C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
                float progress=p8::menuOpacity(now()-fadeStart);
                opacity=closing ? fadeFrom*(1-progress) : progress;
                display->drawBottom(menu,nullptr,false,input.focus,opacity);
                display->present(opacity);
                refresh=false;
            } else gspWaitForVBlank();
            if (closing && opacity<=0) {
                if (restart) {
                    machine->load("romfs:/game","romfs:/game/game.p8","romfs:/game/game.src");
                    timer={};
                    update=draw=upload=wait=0;
                    ticks=uploads=frames=0;
                    first=true;
                }
                menu=Menu::Play;
                closing=false;
                refresh=true;
                consumed=held;
                audio->pause(false);
                double transition=now();
                start=restart ? transition : start+transition-last;
                last=transition;
            }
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
            if (!machine->step(taps | buttons(held & ~consumed))) { refresh=true; break; }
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
        ++frames;
        double elapsed = current-start;
        if (refresh || elapsed>=1) {
            char report[384]{};
            if (stats && elapsed>0) {
                std::snprintf(report,sizeof(report),"Target %d Hz   Ticks %.1f/s\nUploads %.1f/s\n"
                    "Update %.2f ms    Draw %.2f ms\nUpload %.2f ms    Wait %.2f ms\n"
                    "Discarded %.1f ms\nLua %d KiB   Underruns %u\n",
                    machine->hz(),ticks/elapsed,uploads/elapsed,
                    (machine->updateSeconds-update)*1000/std::max(1u,ticks),
                    (machine->drawSeconds-draw)*1000/std::max(1u,ticks),
                    upload*1000/std::max(1u,uploads),wait*1000/frames,timer.discarded*1000,
                    machine->memoryKiB(),unsigned(audio->underruns.load()));
            }
            if (machine->stopped.empty() && (refresh || stats))
                display->drawBottom(menu,stats ? report : nullptr,audio->unavailable());
            refresh=false;
            start=current;
            ticks=uploads=frames=0;
            upload=wait=timer.discarded=0;
            update=machine->updateSeconds;
            draw=machine->drawSeconds;
        }
        display->present();
    }
}
}

int main() {
    osSetSpeedupEnable(true);
    gfxInitDefault();
    if (R_SUCCEEDED(romfsInit())) {
        run();
        romfsExit();
    } else {
        consoleInit(GFX_BOTTOM,nullptr);
        std::printf("Cannot mount RomFS. START: exit");
        while (aptMainLoop()) {
            hidScanInput();
            if (hidKeysDown()&KEY_START) break;
            gspWaitForVBlank();
        }
    }
    gfxExit();
}
