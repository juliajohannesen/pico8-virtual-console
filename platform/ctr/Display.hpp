#pragma once
#include <citro2d.h>

namespace p8 {
class Machine;
class Display {
    C3D_RenderTarget* target = nullptr;
    C3D_Tex texture{};
    uint8_t screen[8192], palette[16];
    bool gpu = false, scene = false;
public:
    bool init();
    void upload(Machine&);
    void present();
    ~Display();
};
}
