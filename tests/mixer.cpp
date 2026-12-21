#include "../source/modules/audio/Mixer.hpp"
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

// Reference values from isolated tones recorded with PICO-8 0.2.7.
static void checkTimbre() {
    Mixer m;
    auto s = m.ram.data()+256;
    s[65]=32;
    s[0]=33 | (3<<6);
    s[1]=15; // full-volume phaser
    m.sfx(0,0);
    render(m,1);
    assert(m.voices[0].phase==1307/65536.0f);
    assert(m.voices[0].detuned==1296/65536.0f);

    s[0]=33 | (1<<6); // organ
    m.sfx(0,0);
    auto pcm = render(m,32*tick);
    auto magnitude = [&](double frequency) {
        double real=0,imag=0;
        for (size_t i=0;i<pcm.size();++i) {
            double phase=6.283185307179586*frequency*i/rate;
            real+=pcm[i]*std::cos(phase);
            imag+=pcm[i]*std::sin(phase);
        }
        return std::hypot(real,imag);
    };
    double ratio=magnitude(879.5)/magnitude(439.75);
    assert(ratio>2.4 && ratio<2.6);

    // Slide from a silent higher note into A, even without a following note.
    s[0]=45; s[1]=0;
    s[2]=33; s[3]=14 | (1<<4);
    m.sfx(0,0);
    render(m,32*tick);
    auto slide=render(m,32*tick);
    assert(slide.front()==0);
    assert(std::abs(slide[100])<150 && audible(slide));
}

// Compare against the pitch order heard in the speed-6 reference, expanded
// to one plain note per tick. The slow group starts 24 ticks into the SFX.
static void checkArpeggio(int effect, int offset, const char* order) {
    Mixer arp, plain;
    auto s = arp.ram.data()+256;
    auto p = plain.ram.data()+256;
    s[65]=6;
    p[65]=1;
    const int pitches[] = {21,33,28,37};
    const int volumes[] = {7,2,5,0};
    for (int i=0;i<4;++i) {
        s[2*(offset+i)]=pitches[i] | (i<<6);
        s[2*(offset+i)+1]=(volumes[i]<<1) | (effect<<4);
    }
    for (int i=0;i<24;++i) {
        int row=i/6;
        p[2*i]=pitches[order[i]-'0'] | (row<<6);
        p[2*i+1]=volumes[row]<<1;
    }
    arp.sfx(0,0,offset);
    plain.sfx(0,0);
    assert(render(arp,24*tick)==render(plain,24*tick));
}

// Compare level and lag-one correlation, independent of the random sequence.
static void checkNoise(int pitch, double level, double correlation) {
    Mixer m;
    auto s = m.ram.data()+256;
    s[0]=pitch | (2<<6);
    s[1]=15; // instrument 6, volume 7
    s[65]=128;
    m.sfx(0,0);
    auto pcm=render(m,128*tick);
    double power=0, lag=0;
    for (size_t i=1;i<pcm.size();++i) {
        power+=double(pcm[i])*pcm[i];
        lag+=double(pcm[i])*pcm[i-1];
    }
    assert(std::abs(std::sqrt(power/(pcm.size()-1))/7800-level)<0.045);
    assert(std::abs(lag/power-correlation)<0.035);
}

static void checkPhaserContinuity() {
    Mixer m;
    std::fill_n(m.ram.begin(),256,64);
    m.ram[0]=0;
    m.ram[4]=1;
    auto first=m.ram.data()+256;
    auto second=first+68;
    first[65]=second[65]=1;
    first[66]=3;
    first[0]=33; first[1]=14; // triangle, then a rest
    first[4]=second[0]=33 | (3<<6);
    first[5]=second[1]=15; // phaser
    m.music(0);
    render(m,2*tick);
    auto& v=m.voices[0];
    assert(v.phase==0 && v.detuned==(1307*tick%65536)/65536.0f);
    render(m,tick);
    assert(m.currentPattern()==1 && v.note==0);
    assert(v.phase==(1307*tick%65536)/65536.0f);
    assert(v.detuned==((1307+1296)*tick%65536)/65536.0f);

    first[4]=33 | (2<<6); // noise leaves the second oscillator one tick behind
    m.music(0);
    render(m,3*tick);
    assert(v.phase==(1307*tick%65536)/65536.0f && v.detuned==0);
}

// Measure phase rather than individual samples during the tick crossfade.
static void checkBends() {
    Mixer m;
    auto s=m.ram.data()+256;
    s[65]=4;
    s[0]=21; s[1]=14 | (1<<4);
    s[2]=45; s[3]=14 | (1<<4);
    s[4]=45; s[5]=14 | (3<<4);
    m.sfx(0,0);
    auto checkTick = [&](int increment) {
        float start=m.voices[0].phase;
        render(m,tick);
        float cycles=start+tick*increment/65536.0f;
        assert(m.voices[0].phase==cycles-std::floor(cycles));
    };
    checkTick(777); // initial slide starts at key 24
    render(m,3*tick);
    // Equal semitone intervals from key 21 to 45.
    for (int step : {653,924,1307,1848}) checkTick(step);
    // Equal frequency intervals down from key 45.
    for (int step : {2615,1961,1307,653}) checkTick(step);
    s[65]=1;
    m.sfx(0,0,2);
    checkTick(2615); // no second tick to lower the pitch
}

static void checkVibrato() {
    Mixer m;
    auto s=m.ram.data()+256;
    s[65]=5; // deliberately out of sync with the 16-tick modulation cycle
    s[66]=1;
    s[67]=4;
    for (int i=0;i<4;++i) {
        s[2*i]=33;
        s[2*i+1]=14 | (2<<4);
    }
    // Measured A4 phase increments, each held for two ticks.
    const int steps[] = {1307,1317,1327,1317,1307,1296,1286,1296};
    auto checkTick = [&](int position) {
        float start=m.voices[0].phase;
        render(m,tick);
        float cycles=start+tick*steps[(position/2)%8]/65536.0f;
        assert(m.voices[0].phase==cycles-std::floor(cycles));
    };
    m.sfx(0,0);
    for (int i=0;i<20;++i) checkTick(i);
    for (int i=5;i<20;++i) checkTick(i); // loop jumps to row 1
    m.sfx(0,0,2);
    checkTick(10);
}

static void checkHardware() {
    Mixer m;
    auto s = m.ram.data()+256;
    s[0]=24; s[1]=14; s[65]=1;
    m.write(0x5f40,1);
    m.sfx(0,0);
    m.sfx(0,1);
    render(m,tick);
    assert(m.status(50)==0 && m.status(51)==1);
    m.write(0x5f40,0);
    m.sfx(-1);
    m.write(0x5f41,0x10);
    m.sfx(0,0);
    auto dry = render(m,tick);
    assert(!audible(render(m,tick)));
    auto echo = render(m,tick);
    assert(dry.front()==-7800 && echo.front()==-3900);
    m.sfx(-1);
    assert(!audible(render(m,4*tick)));

    for (int mask : {1,16}) {
        Mixer fx;
        fx.ram=m.ram;
        fx.write(0x5f43,mask);
        fx.sfx(0,0);
        assert(render(fx,1).front()==(mask==1 ? -1950 : -3900));
        fx.write(0x5f43,0);
        fx.write(0x5f42,mask);
        fx.sfx(0,0);
        int sample=render(fx,1).front();
        assert(mask==1 ? sample>-7800 && sample<-5000 : sample<-7800);
        fx.sfx(-1);
        fx.sfx(0,1);
        assert(render(fx,tick)==dry);
    }
}

static void checkCustom() {
    Mixer m;
    auto s = m.ram.data()+256;
    auto lead = s+8*68;
    s[0]=24; s[1]=14; s[65]=1; s[67]=2; // Alternate tone and rest.
    lead[65]=1;
    for (int i=0;i<8;++i) {
        lead[2*i]=i<3 ? 24 : 36;
        lead[2*i+1]=128|14;
    }
    lead[9]|=3<<4; // Retrigger despite unchanged pitch.
    lead[11]=128;
    m.sfx(8,0);
    for (bool expected : {true,false,true,true,true,false,true,false})
        assert(audible(render(m,tick))==expected);
    assert(m.status(46)==8);

    s[66]=128; s[67]=0;
    std::fill_n(s,64,48);
    m.sfx(8,0);
    assert(render(m,1).front()==3900);
    for (int i=0;i<64;++i) m.write(0x3200+i,208);
    assert(render(m,1).front()==-3900);
}

int main(int argc,char** argv) {
    checkHardware();
    checkCustom();
    checkVibrato();
    checkBends();
    checkPhaserContinuity();
    checkNoise(0,0.40,0.978);
    checkNoise(33,0.49,0.845);
    checkNoise(63,0.87,0.045);
    checkArpeggio(6,0,"001122330011223300112233");
    checkArpeggio(7,4,"222233330000111122223333");
    checkTimbre();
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
