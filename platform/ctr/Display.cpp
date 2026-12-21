#include "Display.hpp"
#include "core/Machine.hpp"

namespace p8 {
bool Display::init() {
    gpu = C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    if (!gpu) return false;
    scene = C2D_Init(32);
    if (!scene) return false;
    C2D_Prepare();
    target = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    if (!target || !C3D_TexInit(&texture,128,128,GPU_RGBA8)) return false;
    C3D_TexSetFilter(&texture,GPU_NEAREST,GPU_NEAREST);
    return true;
}

void Display::upload(Machine& machine) {
    static constexpr uint32_t colors[] = {
    0x000000ff, 0x1d2b53ff, 0x7e2553ff, 0x008751ff,
    0xab5236ff, 0x5f574fff, 0xc2c3c7ff, 0xfff1e8ff,
    0xff004dff, 0xffa300ff, 0xffec27ff, 0x00e436ff,
    0x29adffff, 0x83769cff, 0xff77a8ff, 0xffccaaff,
    0x291814ff, 0x111d35ff, 0x422136ff, 0x125359ff,
    0x742f29ff, 0x49333bff, 0xa28879ff, 0xf3ef7dff,
    0xbe1250ff, 0xff6c24ff, 0xa8e72eff, 0x00b543ff,
    0x065ab5ff, 0x754665ff, 0xff6e59ff, 0xff9d81ff,
    };
    auto screen=machine.screen();
    uint32_t mapped[16];
    for (int i=0;i<16;++i) {
        uint8_t index=machine.peek(0x5f10+i);
        mapped[i]=colors[(index&15)+(index&128 ? 16 : 0)];
    }
    auto pixels = static_cast<uint32_t*>(texture.data);
    // The GPU stores 8x8 tiles in Morton order. Each byte holds two adjacent pixels.
    for (unsigned y=0;y<128;++y) {
        unsigned row = (y/8)*1024 + (y&1)*2 + (y&2)*4 + (y&4)*8;
        for (unsigned x=0;x<128;x+=2) {
            unsigned dst = row + (x/8)*64 + (x&2)*2 + (x&4)*4;
            uint8_t pair = screen[y*64+x/2];
            pixels[dst] = mapped[pair&15];
            pixels[dst+1] = mapped[pair>>4];
        }
    }
    C3D_TexFlush(&texture);
}

void Display::present() {
    static const Tex3DS_SubTexture rect{128,128,0,1,1,0};
    C2D_TargetClear(target,C2D_Color32(0,0,0,255));
    C2D_SceneBegin(target);
    C2D_DrawImageAt({&texture,&rect},80,0,0,nullptr,240.f/128,240.f/128);
    C3D_FrameEnd(0);
}

Display::~Display() {
    if (texture.data) C3D_TexDelete(&texture);
    if (scene) C2D_Fini();
    if (gpu) C3D_Fini();
}
}
