#pragma once
#include <array>
#include <cstdint>

struct lua_State;
namespace p8 {
class Audio;
class Memory {
    std::array<uint8_t,65536> ram{};
    uint8_t* sprites = ram.data();
    uint8_t* video = ram.data()+0x6000;
    void remap();
    int cell(int x, int y) const;
    uint8_t& resolve(uint16_t address) {
        if (address<0x2000) return sprites[address];
        if ((address&0xe000)==0x6000) return video[address&8191];
        return ram[address];
    }
public:
    const auto& bytes() const { return ram; }
    void restore(const std::array<uint8_t,65536>& saved) { ram=saved; remap(); }
    Memory() = default;
    Memory(const Memory&) = delete;
    Memory& operator=(const Memory&) = delete;
    std::array<uint8_t,0x4300> rom{};
    Audio* audio = nullptr;
    void reset();
    uint8_t read(int address) const {
        uint16_t a = address;
        if (a<0x2000) return sprites[a];
        if ((a&0xe000)==0x6000) return video[a&8191];
        return ram[a];
    }
    int read16(int a) const { return int16_t(read(a) | (read(uint16_t(a)+1)<<8)); }
    void write(int address, int value);
    void write16(int a, int v) { write(a,v); write(uint16_t(a)+1,uint16_t(v)>>8); }
    uint8_t* screen() { return video; }
    uint8_t* gfx() { return sprites; }
    int mapWidth() const { return ram[0x5f57] ? ram[0x5f57] : 256; }
    int mapHeight() const;
    int mget(int x, int y) const;
    void mset(int x, int y, int value);
};
void installMemory(lua_State*, Memory&);
}
