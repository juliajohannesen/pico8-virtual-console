#pragma once
#include <citro2d.h>
#include "Menu.hpp"

namespace p8 {
class Machine;
class Display {
    C3D_RenderTarget* target = nullptr;
    C3D_RenderTarget* bottom = nullptr;
    C2D_TextBuf glyphs = nullptr;
    C3D_Tex texture{}, background{}, idle{};
    C3D_Tex icons[3]{}, selectedIcons[2]{};
    Menu cached = Menu::Play;
    Focus cachedFocus{Action::Resume};
    bool gpu = false, scene = false;
public:
    bool init();
    void upload(Machine&);
    void drawBottom(Menu menu, const char* stats, bool noAudio, Focus focus = {}, float opacity = 1);
    void present(float dim = 0);
    ~Display();
};
}
