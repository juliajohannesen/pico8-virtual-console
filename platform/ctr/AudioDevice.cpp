#include "AudioDevice.hpp"

#include <cstdio>

namespace p8 {
void AudioDevice::loadCues() {
    loaded=true;
    const char* names[]={"open","move","accept","back","dialog"};
    static_assert(sizeof names/sizeof *names==int(Cue::Count));
    for (int i=0;i<int(Cue::Count);++i) {
        char path[64];
        std::snprintf(path,sizeof path,"romfs:/game/menu_%s.pcm",names[i]);
        auto file=std::fopen(path,"rb");
        if (!file) continue;
        std::fseek(file,0,SEEK_END);
        long size=std::ftell(file);
        std::rewind(file);
        if (size>0 && size<=128000 && size%2==0) {
            void* data=linearAlloc(size);
            if (data && std::fread(data,1,size,file)==size_t(size)) {
                cues[i].data_vaddr=data;
                cues[i].nsamples=size/2;
                DSP_FlushDataCache(data,size);
            } else if (data) linearFree(data);
        }
        std::fclose(file);
    }
}

void AudioDevice::pause(bool paused) {
    if (paused && !loaded) {
        loadCues();
        for (auto& cue : cues) if (cue.nsamples) { start(); break; }
    }
    lock();
    this->paused=paused;
    if (samples) ndspChnSetPaused(0,paused);
    unlock();
    if (!paused && samples) LightEvent_Signal(&wake);
}

void AudioDevice::discardQueue() {
    if (!samples) return;
    lock();
    ndspChnWaveBufClear(0);
    for (auto& buf : queue) buf.status=NDSP_WBUF_FREE;
    nextBuffer=0;
    unlock();
}

void AudioDevice::play(Cue cue) {
    auto& wave=cues[int(cue)];
    if (!samples || !wave.nsamples) return;
    // Channel zero belongs to the cartridge. Interrupt the last UI cue only.
    ndspChnWaveBufClear(1);
    ndspChnSetRate(1,32000);
    ndspChnSetFormat(1,NDSP_FORMAT_MONO_PCM16);
    float mix[12]={1,1};
    ndspChnSetMix(1,mix);
    wave.status=NDSP_WBUF_FREE;
    ndspChnWaveBufAdd(1,&wave);
}

void AudioDevice::refill() {
    bool primed = false;
    while (true) {
        LightEvent_Wait(&wake);
        if (stopping.load()) return;
        lock();
        if (paused) { unlock(); continue; }
        // If even the newest buffer has finished, the entire queue drained.
        if (primed && queue[(nextBuffer+buffers-1)%buffers].status==NDSP_WBUF_DONE)
            ++underruns;
        for (int i=0;i<buffers;++i) {
            auto& buf = queue[nextBuffer];
            if (buf.status!=NDSP_WBUF_FREE && buf.status!=NDSP_WBUF_DONE) break;
            int16_t* data = samples+nextBuffer*frames;
            mixer.render(data,frames);
            DSP_FlushDataCache(data,frames*sizeof(int16_t));
            ndspChnWaveBufAdd(0,&buf);
            nextBuffer = (nextBuffer+1)%buffers;
        }
        primed = true;
        unlock();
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
        ndspChnWaveBufClear(1);
        ndspExit();
        linearFree(samples);
        samples = nullptr;
    }
    for (auto& cue : cues) if (cue.nsamples) linearFree(const_cast<void*>(cue.data_vaddr));
}
}
