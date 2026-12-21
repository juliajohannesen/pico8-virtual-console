#include "../runtime/audio/mixer.hpp"
#include <cassert>
#include <fstream>
#include <vector>

using namespace p8;

static std::vector<int16_t> render(Mixer& m,int frames) {
    std::vector<int16_t> pcm(frames);
    m.render(pcm.data(),frames);
    return pcm;
}

static bool audible(const std::vector<int16_t>& pcm) {
    return std::any_of(pcm.begin(),pcm.end(),[](int x){ return std::abs(x)>100; });
}

int main(int argc,char** argv) {
    Mixer m;
    assert(!audible(render(m,512)));
    auto s = m.ram.data()+256;
    for (int i=0;i<32;++i) {
        s[2*i]=33; // A440
        s[2*i+1]=14;
    }
    s[65]=5;
    m.sfx(0);
    auto tone = render(m,rate);
    int crossings=0;
    for (int i=1;i<rate;++i) if (tone[i-1]<0 && tone[i]>=0) ++crossings;
    assert(std::abs(crossings-440)<=1);
    m.sfx(-1);
    assert(!audible(render(m,512)));
    s[65]=1;
    s[66]=1;
    s[67]=3;
    m.sfx(0,2);
    render(m,3*tick);
    assert(m.voices[2].note==1);
    assert(m.status(48)==0 && m.status(52)==1);
    m.sfx(-2,2);
    render(m,31*tick);
    assert(m.voices[2].sound==-1);
    m.sfx(0,1,2,1);
    render(m,tick-1);
    assert(m.voices[1].sound==0);
    render(m,1);
    assert(m.voices[1].sound==-1);
    std::fill_n(m.ram.begin(),256,64); // disabled channels
    s[0]=33; s[1]=14; s[65]=1; s[66]=2; s[67]=0;
    m.ram[0]=128; // loop start
    m.ram[4]=0;
    m.ram[5]=192; // loop back
    m.music(0,0,3);
    m.sfx(0);
    assert(m.voices[2].sound==0);
    render(m,tick*2);
    assert(m.currentPattern()==1);
    assert(m.status(54)==1 && m.status(55)==2 && m.status(56)==0);
    render(m,tick);
    assert(m.status(56)==1);
    render(m,tick);
    assert(m.currentPattern()==0);
    m.ram[2]=192; // stop
    render(m,tick*2);
    assert(m.currentPattern()==-1);
    if (argc<2) return 0;

    Mixer demo;
    std::ifstream input(argv[1],std::ios::binary);
    if (!input.read(reinterpret_cast<char*>(demo.ram.data()),demo.ram.size())) return 1;
    std::ofstream preview;
    if (argc>2) preview.open(argv[2],std::ios::binary);
    auto play = [&](int frames) {
        auto pcm=render(demo,frames);
        assert(audible(pcm));
        if (preview.is_open()) preview.write(reinterpret_cast<char*>(pcm.data()),frames*2);
    };
    for (int n=0;n<8;++n) {
        demo.sfx(n);
        play(rate/2);
    }
    demo.music(0,120,3);
    play(rate*3);
    assert(demo.currentPattern()==0);
    demo.sfx(0,3);
    play(rate*2);
    demo.music(-1,240);
    play(rate/4);
    assert(!audible(render(demo,512)));
}
