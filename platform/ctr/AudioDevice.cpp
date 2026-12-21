#include "AudioDevice.hpp"

namespace p8 {
void AudioDevice::refill() {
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
            LightLock_Lock(&mutex);
            mixer.render(data,frames);
            LightLock_Unlock(&mutex);
            DSP_FlushDataCache(data,frames*sizeof(int16_t));
            ndspChnWaveBufAdd(0,&buf);
            nextBuffer = (nextBuffer+1)%buffers;
        }
        primed = true;
    }
}

bool AudioDevice::openDevice() {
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
    worker = threadCreate([](void* p){ static_cast<AudioDevice*>(p)->refill(); },this,16384,std::max(0x18,int(priority)-1),-2,false);
    if (!worker) {
        ndspExit();
        linearFree(samples);
        samples = nullptr;
        return false;
    }
    ndspSetCallback([](void* p){ LightEvent_Signal(static_cast<LightEvent*>(p)); },&wake);
    LightEvent_Signal(&wake);
    return true;
}

AudioDevice::~AudioDevice() {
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
}
}
