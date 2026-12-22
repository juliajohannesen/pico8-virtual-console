#pragma once
#include "Cartridge.hpp"
#include "LuaHeap.hpp"
#include "SaveData.hpp"
#include "modules/audio/Audio.hpp"
#include "modules/graphics/Graphics.hpp"
#include "modules/text/Text.hpp"
#include "modules/input/Input.hpp"
#include "modules/math/Math.hpp"
#include <memory>

struct lua_State;
namespace p8 {
class Machine {
public:
    explicit Machine(Audio* device = nullptr);
    ~Machine();
    Machine(const Machine&) = delete;
    Machine& operator=(const Machine&) = delete;

    bool load(const std::string& runtimeDir, const std::string& cartPath,
              const std::string& sourcePath = "", int seed = 0);
    bool step(unsigned mask);
    const uint8_t* screen() { return memory.screen(); }
    uint8_t peek(unsigned address) const { return memory.read(address); }
    int hz() const { return rateHz; }
    int memoryKiB() const;
    uint64_t cartridgeId() const;
    uint64_t ramId() const;
    bool checkpoint();
    bool rewind();
    void forget();
    std::string error, stopped;
    // Set by extcmd() during the last step, for the frontend to act on.
    bool pauseRequested=false, exitRequested=false;
    double updateSeconds = 0, drawSeconds = 0;
    SaveData saves{memory};

private:
    // The callback that is running, or that flip() left unfinished.
    enum class Phase { Main, Init, Update, Draw };
    std::unique_ptr<Audio> headless;
    Audio& audio;
    Cartridge cartridge;
    Memory memory;
    Graphics graphics{memory};
    Text text{graphics};
    Input input;
    Math math;
    LuaHeap heap;
    struct Snapshot {
        explicit Snapshot(Memory& memory) : saves(memory) {}
        std::array<uint8_t,65536> ram;
        SaveData saves;
        AudioState audio;
        Input input;
        Math math;
        uint8_t secondary[16];
        int x,y,textureBits,margin,seed,hz;
        bool connected,restart,flipped;
        Phase phase;
        uint64_t cart;
    };
    std::unique_ptr<Snapshot> snapshot;
    lua_State* L;
    std::string environment;
    int seed=0, rateHz=30;
    bool restart=false, flipped=false;
    Phase phase=Phase::Main;
    bool boot(unsigned mask);
    bool check(int status);
    // Both leave flipped set if the cart gave up the rest of the frame.
    bool enter(Phase next);
    bool resume();
    bool interrupted() const { return flipped || restart || !stopped.empty(); }
};
}
