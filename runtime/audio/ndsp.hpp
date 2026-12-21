#pragma once
#include <3ds.h>
#include <atomic>
#include <new>
#include "mixer.hpp"

// Lua commands and the NDSP worker share the mixer. Only the worker queues PCM.
namespace p8 {
static Mixer mixer;
constexpr int frames = 384;
constexpr int buffers = 3;
static ndspWaveBuf queue[buffers];
static int16_t* samples = nullptr;
static int nextBuffer = 0;
static bool attempted = false;

static Thread worker = nullptr;
static LightEvent wake;
static LightLock lock;
static std::atomic<bool> stopping{false};
static std::atomic<unsigned> underruns{0};

// Keep the NDSP callback short. Signals can coalesce because each wake
// services every completed buffer in queue order.
static void notify(void*) {
    LightEvent_Signal(&wake);
}

static void refill(void*) {
    bool primed = false;
    while (true) {
        LightEvent_Wait(&wake);
        if (stopping.load()) return;
        // If even the newest buffer has finished, the entire queue drained.
        if (primed && queue[(nextBuffer+buffers-1)%buffers].status==NDSP_WBUF_DONE)
            ++underruns;
        for (int i=0;i<buffers;++i) {
            auto& buf = queue[nextBuffer];
            if (buf.status!=NDSP_WBUF_FREE && buf.status!=NDSP_WBUF_DONE) break;
            int16_t* data = samples+nextBuffer*frames;
            LightLock_Lock(&lock);
            mixer.render(data,frames);
            LightLock_Unlock(&lock);
            DSP_FlushDataCache(data,frames*sizeof(int16_t));
            ndspChnWaveBufAdd(0,&buf);
            nextBuffer = (nextBuffer+1)%buffers;
        }
        primed = true;
    }
}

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
    LightEvent_Init(&wake,RESET_ONESHOT);
    stopping = false;
    // Preempt long Lua frames on the application core, including on Old 3DS.
    s32 priority = 0x30;
    svcGetThreadPriority(&priority,CUR_THREAD_HANDLE);
    worker = threadCreate(refill,nullptr,16384,std::max(0x18,int(priority)-1),-2,false);
    if (!worker) {
        ndspExit();
        linearFree(samples);
        samples = nullptr;
        return false;
    }
    ndspSetCallback(notify,nullptr);
    LightEvent_Signal(&wake);
    return true;
}

// Reconstruct in place to keep the echo buffers off the 3DS stack.
static void clearMixer() {
    mixer.~Mixer();
    new (&mixer) Mixer();
}

static void shutdown() {
    if (samples) {
        ndspSetCallback(nullptr,nullptr);
        stopping = true;
        LightEvent_Signal(&wake);
        threadJoin(worker,UINT64_MAX);
        threadFree(worker);
        worker = nullptr;
        ndspChnWaveBufClear(0);
        ndspExit();
        linearFree(samples);
        samples = nullptr;
    }
    underruns = 0;
    attempted = false;
    nextBuffer = 0;
    clearMixer();
}

static int deviceStatus(lua_State* L) {
    lua_pushboolean(L,!attempted || samples);
    lua_pushinteger(L,underruns.load());
    return 2;
}

static int setByte(lua_State* L) {
    int addr = luaL_checkinteger(L,1);
    if ((addr>=0x3100 && addr<0x4300) || (addr>=0x5f40 && addr<=0x5f43)) {
        int value = luaL_checkinteger(L,2);
        LightLock_Lock(&lock);
        mixer.write(addr,value);
        LightLock_Unlock(&lock);
    }
    return 0;
}
static int playSound(lua_State* L) {
    int n = luaL_checkinteger(L,1);
    int channel = luaL_optinteger(L,2,-1);
    int offset = luaL_optinteger(L,3,0);
    int length = luaL_optinteger(L,4,-1);
    LightLock_Lock(&lock);
    mixer.sfx(n,channel,offset,length);
    LightLock_Unlock(&lock);
    if (n>=0 && !attempted) openDevice();
    return 0;
}
static int playMusic(lua_State* L) {
    int n = luaL_checkinteger(L,1);
    int fade = luaL_optinteger(L,2,0);
    int mask = luaL_optinteger(L,3,0);
    LightLock_Lock(&lock);
    mixer.music(n,fade,mask);
    LightLock_Unlock(&lock);
    if (n>=0 && !attempted) openDevice();
    return 0;
}
static int status(lua_State* L) {
    int id = luaL_checkinteger(L,1);
    LightLock_Lock(&lock);
    int value = mixer.status(id);
    LightLock_Unlock(&lock);
    lua_pushinteger(L,value);
    return 1;
}
static int resetMixer(lua_State*) {
    LightLock_Lock(&lock);
    clearMixer();
    LightLock_Unlock(&lock);
    return 0;
}
static void install(lua_State* L) {
    LightLock_Init(&lock);
    static const luaL_Reg methods[] = {
        {"sfx",playSound},{"music",playMusic},{"write",setByte},{"deviceStatus",deviceStatus},
        {"stat",status},{"reset",resetMixer},{nullptr,nullptr}
    };
    luaL_register(L,"p8audio",methods);
    lua_pop(L,1);
}
}
