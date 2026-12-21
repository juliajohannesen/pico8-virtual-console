#pragma once

#include <cstdint>
#include <string>

struct lua_State;

namespace p8 {
class Machine {
public:
    explicit Machine(void (*installAudio)(lua_State*) = nullptr);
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
    lua_State* L;
    bool check(int status);
};
}
