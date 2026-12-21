#include "Memory.hpp"
#include "modules/audio/Audio.hpp"
#include <algorithm>

namespace p8 {
void Memory::reset() {
    std::copy(rom.begin(),rom.end(),ram.begin());
    std::fill(ram.begin()+rom.size(),ram.end(),0);
    ram[0x5f55] = 0x60;
    ram[0x5f56] = 0x20;
    ram[0x5f57] = 128;
    ram[0x5f25] = 6;
    remap();
}

void Memory::remap() {
    const int map = ram[0x5f56];
    auto window = [&](int reg, int fallback) {
        auto& page = ram[reg];
        if (page!=0 && page!=0x60 &&
            !(page>=0x80 && !(page&31) && (map<0x80 || page+32<=map))) page=fallback;
        return ram.data()+page*256;
    };
    sprites = window(0x5f54,0);
    video = window(0x5f55,0x60);
}

void Memory::write(int address, int value) {
    uint16_t a = address;
    resolve(a) = value;
    if ((a>=0x3100 && a<0x4300) || (a>=0x5f40 && a<=0x5f43)) {
        if (audio) audio->write(a,value);
    } else if (a>=0x5f54 && a<=0x5f56) remap();
}

int Memory::mapHeight() const {
    int base = ram[0x5f56]<<8;
    if (base<0x1000 || (base>=0x3000 && base<0x8000)) return 0;
    int end = base>=0x8000 ? 65536 : (base<0x2000 ? 0x3000 : 0x4000);
    return (end-base)/mapWidth();
}

int Memory::cell(int x, int y) const {
    if (x<0 || x>=mapWidth() || y<0 || y>=mapHeight()) return -1;
    int address = (ram[0x5f56]<<8)+y*mapWidth()+x;
    // By default, the lower map half overlaps the bottom sprite rows.
    return address>=0x3000 && address<0x4000 ? address-0x2000 : address;
}

int Memory::mget(int x, int y) const {
    int a=cell(x,y);
    return a>=0 ? read(a) : ((ram[0x5f36]&16) ? ram[0x5f5a] : 0);
}
void Memory::mset(int x, int y, int value) {
    int a=cell(x,y);
    if (a>=0) write(a,value);
}
}
