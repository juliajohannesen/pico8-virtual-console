// Render the same packed music and SFX RAM used on the 3DS.
#include "../../runtime/audio/mixer.hpp"
#include <fstream>

int main(int argc, char** argv) {
    if (argc!=3) return 1;
    p8::Mixer mixer;
    std::ifstream input(argv[1],std::ios::binary);
    if (!input.read(reinterpret_cast<char*>(mixer.ram.data()),mixer.ram.size())) return 1;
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
