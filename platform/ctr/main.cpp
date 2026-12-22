#include "Display.hpp"
#include "core/Machine.hpp"
#include "core/Scheduler.hpp"
#include "core/RestorePoint.hpp"
#include <sys/stat.h>
#include "AudioDevice.hpp"
#include <cstdio>
#include <cstring>
#include <memory>

namespace {
double now() { return double(svcGetSystemTick()) / SYSCLOCK_ARM11; }

// START returns to the Homebrew Launcher. An installed title closes from the
// HOME Menu instead, like any other game.
bool exitPressed(u32 down) { return envIsHomebrew() && (down&KEY_START); }
const char* exitHint() { return envIsHomebrew() ? "START: exit" : "HOME: exit"; }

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
    auto slot=std::make_unique<p8::RestorePoint>();
    p8::History history;
    auto newSeed=[](){ return 1+int(svcGetSystemTick()%2147483646); };
    auto boot=[](p8::Machine& vm,int seed) {
        return vm.load("romfs:/game","romfs:/game/game.p8","romfs:/game/game.src",seed);
    };
    const char* saveDir="sdmc:/3ds/p8vc";
    mkdir("sdmc:/3ds",0777);
    mkdir(saveDir,0777);
    machine->saves.directory=saveDir;
    history.seed=newSeed();
    if (!display->init()) machine->error = "Display initialization failed";
    else if (boot(*machine,history.seed)) {
        slot->open(saveDir,machine->cartridgeId());
        display->setPreview(*slot);
    }
    bool stats = false, refresh = true, first = true, console = false;
    using p8::Menu;
    Menu menu=Menu::Play;
    using p8::Action;
    using p8::Cue;
    p8::MenuInput input;
    bool closing=false, restart=false, restored=false;
    Action origin=Action::Resume;
    std::unique_ptr<p8::Machine> candidate;
    std::unique_ptr<p8::AudioState> previousAudio;
    size_t cursor=0;
    float loadProgress=0;
    char message[128]{};
    auto returnToMenu=[&]() {
        menu=Menu::Pause;
        input.focus={origin};
        refresh=true;
        audio->play(Cue::Back);
    };
    auto fail=[&](const char* reason) {
        std::snprintf(message,sizeof message,"%s",reason);
        menu=Menu::Error;
        input.focus={Action::Cancel};
        refresh=true;
    };
    double flushed=0;
    double fadeStart=0, resetReveal=-1;
    float fadeFrom=1;
    u32 consumed=0;
    unsigned taps = 0, ticks = 0, uploads = 0, frames = 0, scroll = 0;
    double last = now(), start = last, update = 0, draw = 0, upload = 0, wait = 0;
    p8::Scheduler timer;
    float opacity=1;
    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        if (exitPressed(down)) break;
        if (!machine->error.empty() || (!first && !machine->stopped.empty())) {
            if (!console) {
                machine->saves.flush();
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
                std::printf("%s\n\n%.880s\n\nUp/down: scroll    %s",failed ? "CART ERROR" : "Stopped",message,exitHint());
                refresh = false;
            }
            gspWaitForVBlank();
            continue;
        }
        u32 held=hidKeysHeld();
        consumed &= held;
        auto closeMenu=[&](Cue cue) {
            closing=true;
            fadeStart=now();
            fadeFrom=opacity;
            audio->play(cue);
        };
        auto openMenu=[&]() {
            menu=Menu::Pause;
            machine->saves.flush();
            input={};
            taps=0;
            last=now();
            audio->pause(true);
            audio->play(Cue::Open);
            fadeStart=now();
            opacity=0;
            refresh=true;
        };
        auto finishLoad=[&]() {
            history=slot->history();
            restored=true;
            audio->discardQueue();
            menu=Menu::Loaded;
            input.focus={Action::Cancel};
            refresh=true;
            audio->play(Cue::Accept);
        };
        if (menu==Menu::Loading) {
            bool cancel=(down&KEY_B)!=0;
            if (down&KEY_TOUCH) {
                touchPosition touch{};
                hidTouchRead(&touch);
                cancel |= p8::footer.contains(touch.px,touch.py);
            }
            const auto& masks=slot->history().masks;
            double until=now()+.012;
            bool ok=candidate->error.empty() && candidate->stopped.empty();
            while (!cancel && ok && cursor<masks.size() && now()<until) {
                ok=candidate->step(masks[cursor++]) && candidate->stopped.empty();
            }
            loadProgress=float(cursor)/float(std::max<size_t>(1,masks.size()));
            refresh=true;
            if (cancel || !ok || cursor==masks.size()) {
                audio->replay(false);
                if (!cancel && ok && slot->matches(*candidate)) {
                    machine=std::move(candidate);
                    machine->saves.attach(saveDir);
                    machine->checkpoint();
                    audio->start();
                    finishLoad();
                } else {
                    candidate.reset();
                    audio->restore(*previousAudio);
                    if (cancel) returnToMenu();
                    else fail("Could not reproduce this point.\nYour game is unchanged.");
                }
                previousAudio.reset();
            }
        } else if (menu==Menu::Play && (down & KEY_TOUCH) && !first) {
            openMenu();
        } else if (menu!=Menu::Play && !closing) {
            touchPosition touch{};
            if (held & KEY_TOUCH) hidTouchRead(&touch);
            auto before=input.focus;
            Action action=input.update(menu,buttons(down),down&KEY_A,held&KEY_A,
                                       down&KEY_B,down&KEY_TOUCH,held&KEY_TOUCH,
                                       p8::hit(menu,touch.px,touch.py,slot->available()),slot->available());
            if (action==Action::Resume) {
                closeMenu(Cue::Back);
            } else if (action==Action::Reset || action==Action::Save || action==Action::Load) {
                origin=action;
                menu=action==Action::Save ? Menu::ConfirmSave :
                     action==Action::Load ? Menu::ConfirmLoad : Menu::ConfirmReset;
                input.focus={Action::Cancel};
                audio->play(Cue::Dialog);
            } else if (action==Action::Cancel || (menu==Menu::Error && action==Action::Confirm)) {
                returnToMenu();
            } else if (action==Action::Confirm) {
                if (menu==Menu::ConfirmSave) {
                    if (!history.seed) fail("Session too long to save.");
                    else if (!slot->save(*machine,history)) fail("Could not save the restore point.\nCheck your SD card.");
                    else {
                        display->setPreview(*slot);
                        menu=Menu::Saved;
                        input.focus={Action::Cancel};
                        audio->play(Cue::Accept);
                    }
                } else if (menu==Menu::ConfirmLoad) {
                    if (machine->rewind()) finishLoad();
                    else {
                        previousAudio=std::make_unique<p8::AudioState>();
                        audio->capture(*previousAudio);
                        audio->replay(true);
                        candidate=std::make_unique<p8::Machine>(audio.get());
                        candidate->saves.replay=slot->initialSaves();
                        boot(*candidate,slot->history().seed);
                        cursor=0;
                        loadProgress=0;
                        menu=Menu::Loading;
                        input.focus={Action::Cancel};
                        std::snprintf(message,sizeof message,"Loading restore point...");
                    }
                } else {
                    restart=true;
                    closeMenu(Cue::Accept);
                }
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
                if (restored && refresh) display->upload(*machine);
                display->drawBottom(menu,message,false,input.focus,opacity,loadProgress);
                display->present(restart ? p8::resetShade(p8::pauseShade(fadeFrom),progress)
                                         : p8::pauseShade(opacity));
                refresh=false;
            } else gspWaitForVBlank();
            if (closing && opacity<=0) {
                if (restart) {
                    history.masks.clear();
                    history.seed=newSeed();
                    boot(*machine,history.seed);
                    audio->discardQueue();
                }
                if (restart || restored) {
                    timer={};
                    update=machine->updateSeconds;
                    draw=machine->drawSeconds;
                    upload=wait=0;
                    ticks=uploads=frames=0;
                    first=true;
                }
                menu=Menu::Play;
                closing=false;
                refresh=true;
                consumed=held;
                audio->pause(false);
                double transition=now();
                if (restart) resetReveal=transition;
                start=(restart || restored) ? transition : start+transition-last;
                restart=restored=false;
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
            unsigned mask=taps | buttons(held & ~consumed);
            if (!machine->step(mask)) { refresh=true; break; }
            history.record(mask);
            taps = 0;
            ++ticks;
            changed = true;
            if (!machine->stopped.empty()) refresh=true;
            if (machine->pauseRequested || machine->exitRequested) break;
        }
        if (machine->exitRequested) break;
        if (!machine->error.empty()) continue;
        // At most a second of saved data is lost if the battery runs out.
        if (current-flushed>=1) {
            machine->saves.flush();
            flushed=current;
        }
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
        unsigned shade=0;
        if (resetReveal>=0) {
            float progress=p8::menuOpacity(current-resetReveal);
            shade=p8::resetShade(0,1-progress);
            if (progress>=1) resetReveal=-1;
        }
        display->present(shade);
        // Show the frame that asked for the menu before dimming it.
        if (machine->pauseRequested && machine->error.empty() && machine->stopped.empty()) {
            machine->pauseRequested=false;
            openMenu();
        }
    }
    machine->saves.flush();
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
        std::printf("Cannot mount RomFS. %s",exitHint());
        while (aptMainLoop()) {
            hidScanInput();
            if (exitPressed(hidKeysDown())) break;
            gspWaitForVBlank();
        }
    }
    gfxExit();
}
