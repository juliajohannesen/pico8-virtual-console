// Render the same packed music and SFX RAM used on the 3DS.
#include "modules/audio/Mixer.hpp"
#include "modules/memory/Memory.hpp"
#include "core/Cartridge.hpp"
#include <iostream>
#include <fstream>

int main(int argc, char** argv) {
    if (argc!=3) return 1;
    p8::Mixer mixer;
    p8::Memory memory;
    p8::Cartridge cart;
    std::string error;
    if (!cart.load(argv[1],"",memory,error)) {
        std::cerr << error << '\n';
        return 1;
    }
    std::copy_n(memory.rom.data()+0x3100,mixer.ram.size(),mixer.ram.begin());
    std::ofstream out(argv[2],std::ios::binary);
    mixer.music(0);
    int16_t block[384];
    for (int i=0;i<120*p8::rate && mixer.currentPattern()>=0;i+=384) {
        mixer.render(block,384);
        out.write(reinterpret_cast<char*>(block),sizeof(block));
    }
    out.close();
    return out && mixer.currentPattern()<0 ? 0 : 1;
}
