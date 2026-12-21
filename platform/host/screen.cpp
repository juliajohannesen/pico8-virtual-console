#include "core/Machine.hpp"
#include <cstdio>
#include <cstdlib>

// Capture a deterministic title screen for the HOME Menu presentation.
// Writes the packed 128x128 screen followed by its 16-entry palette.
int main(int argc, char** argv) {
    if (argc != 5) {
        std::fprintf(stderr, "usage: screen-capture runtime cart ticks output\n");
        return 2;
    }
    std::FILE* out = std::fopen(argv[4], "wb");
    if (!out) return 1;
    p8::Machine machine;
    if (!machine.load(argv[1], argv[2], "", 1)) {
        std::fclose(out);
        return 0;
    }
    int ticks = std::atoi(argv[3]);
    for (int i=0;i<ticks && machine.error.empty();++i) machine.step(0);
    if (machine.error.empty()) {
        std::fwrite(machine.screen(), 1, 8192, out);
        uint8_t palette[16];
        for (int i=0;i<16;++i) palette[i] = machine.peek(0x5f10 + i);
        std::fwrite(palette, 1, 16, out);
    }
    std::fclose(out);
    return 0;
}
