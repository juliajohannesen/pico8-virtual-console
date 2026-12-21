#include "core/Machine.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

static unsigned checksum(p8::Machine& machine, unsigned base, unsigned size) {
    unsigned a = 1, b = 0;
    for (unsigned i=0;i<size;++i) {
        a = (a + machine.peek(base+i)) % 65521;
        b = (b + a) % 65521;
    }
    return (b<<16) | a;
}

int main(int argc, char** argv) {
    int count = argc>3 ? std::atoi(argv[3]) : 300;
    if (argc<3 || argc>4 || count<=0) {
        std::fprintf(stderr,"usage: native-host runtime translated.p8 [ticks]\n");
        return 2;
    }
    p8::Machine machine;
    if (!machine.load(argv[1],argv[2],"",1)) {
        std::fprintf(stderr,"%s\n",machine.error.c_str());
        return 1;
    }
    std::vector<double> samples;
    std::puts("tick,ram,screen,palette");
    for (int tick=1;tick<=count;++tick) {
        unsigned mask = tick>=120 ? 2 : 0;
        if (tick==30 || (tick>=120 && tick%40<4)) mask |= 16;
        if (tick>=120 && tick%40==10) mask |= 32;
        using namespace std::chrono;
        auto start = steady_clock::now();
        if (!machine.step(mask)) {
            std::fprintf(stderr,"%s\n",machine.error.c_str());
            return 1;
        }
        samples.push_back(duration<double,std::milli>(steady_clock::now()-start).count());
        if (tick%30==0 || tick==1)
            std::printf("%d,%08x,%08x,%08x\n",tick,checksum(machine,0,65536),
                        checksum(machine,0x6000,8192),checksum(machine,0x5f10,16));
    }
    std::sort(samples.begin(),samples.end());
    std::fprintf(stderr,"host ms   update %.3f   draw %.3f   step p95 %.3f\n",
        machine.updateSeconds*1000/count,machine.drawSeconds*1000/count,
        samples[samples.size()-1-samples.size()/20]);
}
