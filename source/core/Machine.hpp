#pragma once

#include <cstdint>
#include <string>
#include "modules/graphics/Graphics.hpp"
#include "modules/text/Text.hpp"

struct lua_State;

namespace p8 {
class Machine {
public:
    explicit Machine(void (*installAudio)(lua_State*) = nullptr,
                     void (*writeAudio)(int,uint8_t) = nullptr);
    ~Machine();
    Machine(const Machine&) = delete;
    Machine& operator=(const Machine&) = delete;

    bool load(const std::string& runtimeDir, const std::string& cartPath,
              const std::string& sourcePath = "", int seed = 0);
    bool step(unsigned mask);
    void pixels(uint8_t* screen, uint8_t* palette);
    uint8_t peek(unsigned address);
    int hz() const;
    int memoryKiB() const;

    std::string error, stopped;
    double updateSeconds = 0, drawSeconds = 0;

private:
    Memory memory;
    Graphics graphics{memory};
    Text text{graphics};
    static int install(lua_State*);
    lua_State* L;
    bool check(int status);
};
}
