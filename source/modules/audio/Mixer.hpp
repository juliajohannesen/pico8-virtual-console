#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace p8 {
constexpr int rate = 22050;
constexpr int tick = 183;

struct Voice {
    int sound = -1, note = 0, elapsed = 0, remaining = -1;
    bool music = false, released = false;
    float phase = 0, detuned = 0, noise = 0;
    int custom = -1, lastPitch = -1;
    struct Tail {
        float phase = 0, detuned = 0, step = 0, volume = 0;
        int instrument = 0;
        bool bend = false;
    } tail;

    // Adjacent music patterns share the channel's oscillators even if
    // the preceding SFX ended on exactly the pattern boundary.
    void nextPattern() {
        Voice idle;
        idle.phase = phase;
        idle.detuned = detuned;
        *this = idle;
    }
};

// The filter byte packs two switches followed by three base-3 settings.
struct Filters {
    bool noiz = false, buzz = false;
    int detune = 0, reverb = 0, dampen = 0;

    void enable(int flags) {
        noiz |= (flags&2)!=0;
        buzz |= (flags&4)!=0;
        detune = std::max(detune,flags/8%3);
        reverb = std::max(reverb,flags/24%3);
        dampen = std::max(dampen,flags/72%3);
    }
};

struct Channel {
    Voice instrument;
    Filters filters;
    float harmony = 0, low = 0, held = 0;
    bool repeat = false;
    std::array<float,4*tick> delay{};
    int cursor = 0, echo = 0, tail = 0;

    float process(float value, int distortion) {
        if (filters.reverb && value!=0) {
            echo = filters.reverb*2*tick;
            tail = echo*12;
        }
        if (tail>0) {
            int tap = (cursor+4*tick-echo)%(4*tick);
            float wet = (filters.reverb ? value : 0) + delay[tap]*0.5f;
            value = filters.reverb ? wet : value+wet;
            if (--tail==0) delay.fill(0);
            else delay[cursor] = wet;
            cursor = (cursor+1)%(4*tick);
        }
        if (filters.dampen) {
            low += (value-low)*(filters.dampen==1 ? 0.5f : 0.25f);
            value = low;
        } else low = value;
        if (distortion) {
            // The two modes quantize toward zero or away from zero.
            constexpr float quantum = 4096.0f/16128;
            float units = std::abs(value)/quantum;
            value = std::copysign((distortion==1 ? std::floor(units) : std::ceil(units))*quantum,value);
        }
        return value;
    }
};

class Mixer {
    std::array<Channel,4> channels{};
    std::array<uint8_t,4> hardware{};
    int control(int reg, int ch) const {
        return (hardware[reg]>>ch)&0x11;
    }

    std::array<float, 64> steps{};
    uint32_t seed = 0x9e3779b9u;
    int pattern = -1, patternLeft = 0, reserved = 0, fadeLeft = 0;
    unsigned patterns = 0, patternSamples = 0;
    float gain = 1, fadeStep = 0;

    const uint8_t* sound(int id) const { return ram.data() + 256 + id*68; }
    static int duration(const uint8_t* s) { return std::max(1, int(s[65])) * tick; }
    static bool loops(const uint8_t* s) { return s[66] < s[67] && s[67] <= 32; }
    static int length(const uint8_t* s) {
        return s[67] == 0 && s[66] > 0 ? std::min(32, int(s[66])) : 32;
    }

    void stopMusic() {
        for (auto& v : voices) if (v.music) v = {};
        pattern = -1;
        reserved = fadeLeft = 0;
    }

    void startPattern(int id) {
        if (id >= 64) { stopMusic(); return; }
        pattern = id;
        patternSamples = 0;
        ++patterns;
        patternLeft = 0;
        int longest = 0;
        for (int i=0; i<4; ++i) {
            auto& v = voices[i];
            int entry = ram[id*4+i];
            if (entry & 64) {
                if (v.music) v = {};
                continue;
            }
            int n = entry & 63;
            const auto* s = sound(n);
            int samples = length(s)*duration(s)*(control(0,i)&1 ? 2 : 1);
            longest = std::max(longest,samples);
            if (!patternLeft && !loops(s)) patternLeft = samples;
            if (v.music) v.nextPattern();
            else v = {};
            channels[i].repeat = false;
            channels[i].harmony = 0;
            v.sound = n;
            v.music = true;
        }
        if (!patternLeft) patternLeft = longest;
        if (!patternLeft) stopMusic();
    }

    void advancePattern() {
        const auto* row = ram.data()+pattern*4;
        if (row[2]&128) { stopMusic(); return; }
        int next = pattern+1;
        if (row[1]&128) {
            next = pattern;
            while (next>0 && !(ram[next*4]&128)) --next;
        }
        startPattern(next);
    }

    static float triangle(float p) { return 1-4*std::abs(p-0.5f); }

    float randomSample() {
        seed ^= seed<<13;
        seed ^= seed>>17;
        seed ^= seed<<5;
        return float(seed>>16)/32768-1;
    }

    float noise(Voice& v, float step, bool brown) {
        // One-pole colored noise plus an independent broadband component.
        // Fit to RMS and short-lag autocorrelation of PICO-8 0.2.7 noise.
        // Index by phase increment so slides and drops shift the spectrum too.
        struct Filter { float feedback, drive, white; };
        // One table interval is C1 (388 phase units per sample).
        static constexpr Filter filters[] = {
            {.999f,.075f,.032f}, {.970f,.169f,.065f}, {.935f,.264f,.105f},
            {.892f,.362f,.144f}, {.848f,.462f,.191f}, {.800f,.570f,.230f},
            {.750f,.680f,.250f}, {.705f,.790f,.260f}, {.659f,.883f,.259f},
            {.620f,.930f,.400f}, {.550f,1.00f,.510f}, {.400f,1.20f,.320f},
            {.300f,1.32f,.160f}, {.230f,1.38f,0}, {.170f,1.43f,0},
            {.130f,1.46f,0}, {.103f,1.477f,0}, {.080f,1.49f,0},
            {.060f,1.50f,0}, {.045f,1.51f,0}
        };
        float pos = std::clamp(step*(65536.0f/388),0.5f,19.0f);
        int i = std::min(int(pos),18);
        float t = pos-i;
        auto a = filters[i], b = filters[i+1];
        float low = randomSample();
        float high = float(seed&65535)/32768-1;
        v.noise = v.noise*(a.feedback+t*(b.feedback-a.feedback))
                + low*(a.drive+t*(b.drive-a.drive));
        return std::clamp(v.noise+(brown ? 0 : high)*(a.white+t*(b.white-a.white)), -1.54f,1.54f);
    }

    static float buzzyTriangle(float p) {
        if (p<0.5f) return 3.6f*p-1;
        if (p<0.875f) return 2-2.4f*p;
        return 5.5f-6.5f*p;
    }

    float wave(Voice& v, int instrument, float step, const Filters& f) {
        float p = v.phase;
        v.phase += step;
        if (v.phase>=1) v.phase -= 1;
        if (instrument<6) v.detuned = v.phase;
        if (f.buzz) {
            switch (instrument) {
                case 0: return buzzyTriangle(p);
                case 1: return p<0.9375f ? p*(2/0.9375f)-1 : 31-32*p;
                case 2: return p-0.61f;
                case 3: return p<0.5625f ? -0.5f : 0.5f;
                case 4: return p<0.78125f ? -0.5f : 0.5f;
                case 5: return p<0.5f ? triangle(2*p)*0.45f-0.075f
                                      : triangle(2*p-1)*0.3f-0.05f;
            }
        }
        switch (instrument) {
            case 0: return triangle(p);
            case 1: return p<0.875f ? p*(2/0.875f)-1 : 15-16*p;
            case 2: return (2*p-1)*(2.0f/3);
            case 3: return p<0.5f ? 0.5f : -0.5f;
            case 4: return p<0.3125f ? 0.5f : -0.5f;
            case 5:
                // Organ has two unequal triangular peaks per cycle.
                return p<0.5f ? triangle(2*p)*(2.0f/3)
                              : triangle(2*p-1)*(4.0f/9)-2.0f/9;
            case 6:
                // A phaser immediately following noise starts one tick behind.
                if (v.elapsed%tick==0) v.detuned = p;
                if (f.noiz) {
                    // Sample-and-hold noise. The oscillator sets the update rate.
                    if (v.phase<p || v.elapsed==0) {
                        v.noise = randomSample()*0.5f;
                    }
                    return v.noise;
                }
                return noise(v,step,f.buzz);
            default:
                float second = v.detuned;
                v.detuned += std::floor(step*(65536-512))/65536;
                if (v.detuned>=1) v.detuned -= 1;
                return f.buzz ? (2*buzzyTriangle(p)+buzzyTriangle(second))/3
                              : (2*triangle(p)+triangle(second))/3;
        }
    }

    float oscillator(Voice& v, Channel& ch, int instrument, float step) {
        const auto& f = ch.filters;
        float value = wave(v,instrument,step,f);
        if (!f.detune || instrument==6) return value;
        float ratio = f.detune==1 ? 255.0f/256 : 255.0f/128;
        if (instrument==0) ratio = f.detune==1 ? 0.75390625f : 1.5f;
        if (instrument==7) ratio = f.detune==1 ? 125.0f/128 : 127.0f/64;
        Voice other;
        other.phase = ch.harmony;
        float increment = std::floor(step*ratio*65536)/65536;
        float second = wave(other,instrument==7 ? 0 : instrument,increment,f);
        ch.harmony = other.phase;
        return (value+0.5f*second)*(5.0f/6);
    }

    // A child uses the same tracker but cannot launch another instrument.
    float sample(Voice& v, Channel& ch, float transpose, bool child=false) {
        const auto* s = sound(v.sound);
        ch.filters.enable(s[64]);
        int size = duration(s);
        int index = v.note;
        int lo = s[index*2], hi = s[index*2+1];
        bool custom = !child && (hi&128);
        int instrument = (lo>>6)|((hi&1)<<2);
        bool wavetable = custom && (sound(instrument)[66]&128);
        int effect = (hi>>4)&7;
        int pitch = lo&63;
        if (effect>=6) {
            int stride = tick*(effect==6 ? 4 : 8)/(s[65]<=8 ? 2 : 1);
            // The arpeggio clock follows the position in the entire SFX.
            int selected = (index&~3) + ((index*size+v.elapsed)/stride)%4;
            // Only pitch cycles. Timbre and volume follow the tracker row.
            pitch = s[selected*2]&63;
        }
        float step = steps[pitch], volume = float((hi>>1)&7)/7;
        // Tracker effects advance in whole ticks, including the initial
        // tick at the starting pitch.
        float progress = (effect==1 || (effect>=3 && effect<=5))
            ? float(v.elapsed/tick)/std::max(1,int(s[65])) : 0;
        if (effect==1) {
            // First-row slides start at key 24 with the target volume.
            int from = index ? s[index*2-2]&63 : 24;
            float startVolume = index ? float((s[index*2-1]>>1)&7)/7 : volume;
            float key = from+(pitch-from)*progress;
            int lower = int(key);
            step = steps[lower]+(steps[std::min(63,lower+1)]-steps[lower])*(key-lower);
            step = std::floor(step*65536)/65536;
            volume = startVolume+(volume-startVolume)*progress;
        } else if (effect==2) {
            // Two ticks per step. Using the SFX position preserves phase
            // across short notes and follows loop jumps and playback offsets.
            constexpr int depth[] = {0,1,2,1,0,-1,-2,-1};
            int phase = ((index*size+v.elapsed)/(2*tick))%8;
            step = std::floor(step*65536*(128+depth[phase])/128)/65536;
        } else if (effect==3 && (!custom || wavetable)) {
            step = std::floor(step*65536*(1-progress))/65536;
        } else if (effect==4) volume *= progress;
        else if (effect==5) volume *= 1-progress;
        step = std::min(0.5f,step*transpose);
        bool bend = effect>=1 && effect<=3;
        int offset = v.elapsed%tick;
        auto& tail = v.tail;
        float value = 0;
        if (custom) {
            auto& inner = ch.instrument;
            const auto* data = sound(instrument);
            // Effect 3 inverts retriggering for sequences. Waveforms use
            // normal pitch drops. A rest always rearms the next note.
            bool retrigger = (v.lastPitch!=pitch) != (effect==3);
            if (!(hi&14) && effect!=1) {
                v.custom = -1;
            } else {
                if (v.custom!=instrument || (!wavetable && v.elapsed==0 && retrigger)) {
                    inner = {};
                    inner.sound = instrument;
                }
                v.custom = instrument;
                v.lastPitch = pitch;
                if (wavetable) {
                    // Waveform mode stores signed PCM in the 64 note bytes.
                    ch.filters.enable(data[64]);
                    int byte = data[int(inner.phase*64)];
                    value = (byte<128 ? byte : byte-256)*(volume/96);
                    inner.phase += step;
                    if (inner.phase>=1) inner.phase-=1;
                } else if (inner.sound>=0) {
                    value = volume*sample(inner,ch,step/steps[24],true);
                }
            }
        } else {
            v.custom = -1;
            // Silent rows reset the main oscillator, except when sliding to zero.
            if ((hi&14)==0 && effect!=1) v.phase = 0;
            else value = oscillator(v,ch,instrument,step)*volume;

            // PICO-8 briefly overlaps the previous tick with the new pitch.
            // Continue the old oscillator separately so the new one stays in tune.
            constexpr int overlap = 64;
            if (offset<overlap && (bend || tail.bend) && tail.instrument!=6 && instrument!=6) {
                Voice old;
                old.phase = tail.phase;
                old.detuned = tail.detuned;
                float before = wave(old,tail.instrument,tail.step,ch.filters)*tail.volume;
                tail.phase = old.phase;
                tail.detuned = old.detuned;
                value += (before-value)*(1-float(offset)/overlap);
            }
            if (offset==tick-1) tail = {v.phase,v.detuned,step,volume,instrument,bend};
        }
        if (++v.elapsed>=size) {
            v.elapsed = 0;
            ++v.note;
            if (!v.released && loops(s) && v.note==s[67]) v.note = s[66];
            if ((v.remaining>0 && --v.remaining==0) || v.note>=length(s)) {
                // advancePattern runs after this sample and owns the handoff.
                if (!v.music || patternLeft!=1) v = {};
            }
        }
        return value;
    }

public:
    // Packed cartridge RAM from 0x3100 up to (but excluding) 0x4300.
    std::array<uint8_t, 0x1200> ram{};
    std::array<Voice, 4> voices{};
    Mixer() {
        // Measured from a 64-note triangle sweep in PICO-8 0.2.7.
        // Phase increments use 16 fractional bits and truncate by octave.
        constexpr int octave[] = {6216,6584,6976,7392,7832,8296,8796,9320,9876,10460,11080,11696};
        for (int i=0;i<64;++i) steps[i] = (octave[i%12] >> (5-i/12))/65536.0f;
    }
    void write(int addr, uint8_t value) {
        if (addr>=0x3100 && addr<0x4300) ram[addr-0x3100]=value;
        if (addr>=0x5f40 && addr<=0x5f43) hardware[addr-0x5f40]=value;
    }

    int status(int id) const {
        if (id>=46 && id<=49) return voices[id-46].sound;
        if (id>=50 && id<=53) {
            const auto& v = voices[id-50];
            return v.sound<0 ? -1 : v.note;
        }
        if (id==54) return pattern;
        if (id==55) return patterns;
        if (id==56 && pattern>=0) return patternSamples/tick;
        return 0;
    }
    int currentPattern() const { return pattern; }

    void sfx(int n, int channel=-1, int offset=0, int count=-1) {
        if (channel < -2 || channel>3 || n < -2 || n>63) return;
        if (n<0 || channel==-2) {
            for (int i=0;i<4;++i) {
                if (channel>=0 && channel!=i) continue;
                auto& v = voices[i];
                if (n==-2) v.released = true;
                else if (n==-1 || v.sound==n) {
                    v = {};
                    auto& ch = channels[i];
                    ch.repeat = false;
                    ch.low = 0;
                    if (ch.tail) ch.delay.fill(0);
                    ch.tail = 0;
                }
            }
            return;
        }
        if (offset<0 || offset>=32 || count==0) return;
        if (channel==-1) {
            for (int i=0;i<4;++i) {
                if (reserved & (1<<i)) continue;
                if (voices[i].sound<0) { channel=i; break; }
                if (channel<0 || voices[i].sound==n) channel=i;
            }
            if (channel<0) return;
        }
        auto& v = voices[channel];
        v = {};
        channels[channel].harmony = 0;
        channels[channel].repeat = false;
        v.sound=n;
        v.note=offset;
        v.remaining=count;
    }

    void music(int n, int ms=0, int mask=0) {
        if (n < -1 || n>63) return;
        if (n==-1 && ms<=0) { stopMusic(); return; }
        if (n>=0) {
            patterns=0;
            reserved=mask&15;
            gain=ms>0 ? 0 : 1;
            startPattern(n);
        }
        fadeLeft = int(int64_t(std::clamp(ms,0,32767))*rate/1000);
        fadeStep = fadeLeft ? (n<0 ? -gain : 1.0f)/fadeLeft : 0;
    }

    void render(int16_t* out, int frames) {
        for (int i=0;i<frames;++i) {
            float mix=0;
            for (int j=0;j<4;++j) {
                auto& v = voices[j];
                auto& ch = channels[j];
                if (v.sound<0 && !ch.tail && !ch.repeat) continue;
                int speed = control(0,j);
                if (ch.repeat && (speed&1)) {
                    ch.repeat = false;
                    mix += ch.held;
                    continue;
                }
                ch.repeat = speed&1;
                ch.filters = {};
                float value = 0;
                if (v.sound>=0) {
                    float level = v.music ? gain : 1;
                    value = level*sample(v,ch,speed&16 ? 0.5f : 1.0f);
                    int reverb = control(1,j), damp = control(3,j);
                    if (reverb) ch.filters.reverb = reverb&1 ? 2 : 1;
                    if (damp) ch.filters.dampen = damp&1 ? 2 : 1;
                }
                ch.held = ch.process(value,control(2,j));
                mix += ch.held;
            }
            out[i] = int16_t(std::clamp(mix,-4.0f,4.0f)*7800);
            if (fadeLeft>0) {
                gain += fadeStep;
                if (--fadeLeft==0) {
                    if (fadeStep<0) stopMusic();
                    else gain=1;
                }
            }
            if (pattern>=0) ++patternSamples;
            if (pattern>=0 && --patternLeft==0) advancePattern();
        }
    }
};
}
