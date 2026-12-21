#pragma once
#include <3ds.h>
#include "mixer.hpp"

// P8VC owns NDSP while love.audio is disabled. Only the main thread touches
// the mixer. NDSP consumes completed buffers asynchronously.
namespace p8 {
static Mixer mixer;
constexpr int frames = 384;
constexpr int buffers = 3;
static ndspWaveBuf queue[buffers];
static int16_t* samples = nullptr;
static int nextBuffer = 0;
static bool attempted = false;

static bool openDevice() {
    if (attempted) return samples != nullptr;
    attempted = true;
    if (R_FAILED(ndspInit())) return false;
    samples = static_cast<int16_t*>(linearAlloc(sizeof(int16_t)*frames*buffers));
    if (!samples) { ndspExit(); return false; }
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
    ndspChnSetRate(0,rate);
    ndspChnSetFormat(0,NDSP_FORMAT_MONO_PCM16);
    float mix[12] = {1,1};
    ndspChnSetMix(0,mix);
    for (int i=0;i<buffers;++i) {
        queue[i] = {};
        queue[i].data_pcm16 = samples+i*frames;
        queue[i].nsamples = frames;
    }
    return true;
}

static void shutdown() {
    if (samples) {
        ndspChnWaveBufClear(0);
        ndspExit();
        linearFree(samples);
        samples = nullptr;
    }
    attempted = false;
    nextBuffer = 0;
    mixer = Mixer{};
}

static int pump(lua_State* L) {
    if (samples) {
        for (int i=0;i<buffers;++i) {
            auto& buf = queue[nextBuffer];
            if (buf.status!=NDSP_WBUF_FREE && buf.status!=NDSP_WBUF_DONE) break;
            int16_t* data = samples+nextBuffer*frames;
            mixer.render(data,frames);
            DSP_FlushDataCache(data,frames*sizeof(int16_t));
            ndspChnWaveBufAdd(0,&buf);
            nextBuffer = (nextBuffer+1)%buffers;
        }
    }
    lua_pushboolean(L,!attempted || samples);
    return 1;
}

static int setByte(lua_State* L) {
    int addr = luaL_checkinteger(L,1);
    if (addr>=0x3100 && addr<0x4300) mixer.ram[addr-0x3100] = luaL_checkinteger(L,2);
    return 0;
}
static int playSound(lua_State* L) {
    int n = luaL_checkinteger(L,1);
    if (n>=0) openDevice();
    mixer.sfx(n,luaL_optinteger(L,2,-1),luaL_optinteger(L,3,0),luaL_optinteger(L,4,-1));
    return 0;
}
static int playMusic(lua_State* L) {
    int n = luaL_checkinteger(L,1);
    if (n>=0) openDevice();
    mixer.music(n,luaL_optinteger(L,2,0),luaL_optinteger(L,3,0));
    return 0;
}
static int status(lua_State* L) {
    lua_pushinteger(L,mixer.status(luaL_checkinteger(L,1)));
    return 1;
}
static int resetMixer(lua_State*) {
    mixer = Mixer{};
    return 0;
}
static void install(lua_State* L) {
    static const luaL_Reg methods[] = {
        {"sfx",playSound},{"music",playMusic},{"write",setByte},{"pump",pump},
        {"stat",status},{"reset",resetMixer},{nullptr,nullptr}
    };
    luaL_register(L,"p8audio",methods);
    lua_pop(L,1);
}
}
