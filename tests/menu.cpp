#include "../platform/ctr/Menu.hpp"
#include <cassert>

using namespace p8;

int main() {
    static_assert(!isConfirmation(Menu::Play) && !isConfirmation(Menu::Pause));
    static_assert(!isConfirmation(Menu::Loading) && !isConfirmation(Menu::Error));
    static_assert(isConfirmation(Menu::ConfirmReset) && isConfirmation(Menu::ConfirmSave)
                  && isConfirmation(Menu::ConfirmLoad));
    static_assert(hit(Menu::Play,229,156)==Action::None);
    static_assert(hit(Menu::Play,86,37)==Action::None);
    static_assert(hit(Menu::Pause,86,37)==Action::Resume);
    static_assert(hit(Menu::Pause,86,203)==Action::Reset);
    static_assert(hit(Menu::Pause,86,120)==Action::Save);
    static_assert(hit(Menu::Pause,244,187)==Action::None);
    static_assert(hit(Menu::Pause,244,187,true)==Action::Load);
    static_assert(hit(Menu::ConfirmSave,229,199)==Action::Confirm);
    static_assert(hit(Menu::ConfirmLoad,91,199)==Action::Cancel);
    static_assert(hit(Menu::ConfirmReset,91,199)==Action::Cancel);
    static_assert(hit(Menu::ConfirmReset,229,199)==Action::Confirm);
    static_assert(hit(Menu::ConfirmReset,160,156)==Action::None);

    static_assert(hit(Menu::ConfirmSave,159,178)==Action::Cancel);
    static_assert(hit(Menu::ConfirmSave,160,178)==Action::Confirm);
    static_assert(hit(Menu::Saved,298,218)==Action::Cancel);
    static_assert(hit(Menu::Loaded,30,200)==Action::Cancel);
    static_assert(hit(Menu::Loaded,160,120)==Action::None);
    assert(skin::pixel(Menu::ConfirmSave,51,49)==0xe4ede4ff);
    assert(skin::pixel(Menu::ConfirmSave,51,54)==0xfefefeff);
    assert(skin::pixel(Menu::ConfirmLoad,51,49)==0xe4ede4ff);
    assert(skin::pixel(Menu::ConfirmSave,159,200)==0x8c8c8cff);
    assert(skin::pixel(Menu::Saved,159,200)==0xc3d5c3ff);

    static_assert(menuOpacity(0)==0);
    static_assert(menuOpacity(.1)==.5f);
    static_assert(menuOpacity(.2)==1);
    static_assert(menuOpacity(1)==1);
    static_assert(progressWidth(-1)==0 && progressWidth(0)==0);
    static_assert(progressWidth(.5f)==118);
    static_assert(progressWidth(1)==236 && progressWidth(2)==236);

    static_assert(pauseShade(1)==155 && pauseShade(0)==0);
    static_assert(resetShade(pauseShade(1),menuOpacity(0))==155);
    static_assert(resetShade(pauseShade(1),menuOpacity(.1))==205);
    static_assert(resetShade(pauseShade(1),menuOpacity(.2))==255);
    static_assert(resetShade(0,1-menuOpacity(0))==255);
    static_assert(resetShade(0,1-menuOpacity(.1))==128);
    static_assert(resetShade(0,1-menuOpacity(.2))==0);

    MenuInput input;
    auto pad=[&](Menu page,unsigned dirs,bool press=false,bool back=false) {
        return input.update(page,dirs,press,press,back,false,false,Action::None);
    };
    assert(input.focus.selected==Action::Resume);
    pad(Menu::Pause,8);
    assert(input.focus.selected==Action::Save);
    pad(Menu::Pause,2);
    assert(input.focus.selected==Action::Save);
    input.update(Menu::Pause,2,false,false,false,false,false,Action::None,true);
    assert(input.focus.selected==Action::Load);
    pad(Menu::Pause,1);
    assert(input.focus.selected==Action::Save);
    pad(Menu::Pause,8);
    assert(input.focus.selected==Action::Reset);
    pad(Menu::Pause,4);
    pad(Menu::Pause,4);
    assert(input.focus.selected==Action::Resume);
    pad(Menu::Pause,8);
    assert(pad(Menu::Pause,8,true)==Action::None && input.focus.pressed);
    assert(pad(Menu::Pause,0)==Action::Reset && !input.focus.pressed);
    for (auto page : {Menu::ConfirmReset,Menu::ConfirmSave,Menu::ConfirmLoad}) {
        assert(pad(page,0,true)==Action::None && input.focus.pressed);
        assert(pad(page,0)==Action::Confirm);
        assert(pad(page,0,false,true)==Action::Cancel);
    }
    for (auto page : {Menu::Saved,Menu::Loaded}) {
        assert(pad(page,0,true)==Action::None);
        assert(pad(page,0)==Action::Cancel);
    }
    assert(pad(Menu::Pause,0,false,true)==Action::Resume);

    auto touch=[&](Action under,bool down,bool held) {
        return input.update(Menu::Pause,0,false,false,false,down,held,under);
    };
    touch(Action::Reset,true,true);
    assert(input.focus.pressed);
    touch(Action::None,false,true);
    assert(touch(Action::None,false,false)==Action::None);
    touch(Action::Resume,true,true);
    assert(touch(Action::None,false,false)==Action::Resume);

    constexpr Focus selected{Action::Resume};
    constexpr Focus pressed{Action::Resume,true};
    static_assert(selected.highlighted(Action::Resume) && !selected.highlighted(Action::Reset));
    static_assert(!pressed.highlighted(Action::Resume));
    // Fully opaque shadow, intermediate luminance and face of the return arrow.
    assert(skin::iconPixel(0x0f,true,10,32)==0x329632ff);
    assert(skin::iconPixel(0x1f,true,22,32)==0x3f9d3fff);
    assert(skin::iconPixel(0xff,true,12,32)==0xf0fff0ff);
    assert(skin::iconPixel(0xff,false,23,64)==0x00a229ff);
    for (int la=0;la<256;++la) {
        auto white=skin::iconPixel(la,selected.highlighted(Action::Resume),10,32);
        auto green=skin::iconPixel(la,pressed.highlighted(Action::Resume),10,32);
        assert((white&255)==unsigned((la&15)*17));
        assert((green&255)==(white&255));
        assert(((green>>16)&255)>(green>>24));
        assert(((green>>16)&255)>((green>>8)&255));
    }

    // The outer arc must blend with the checkerboard on both sides.
    constexpr auto bg=0x999999ffu;
    for (auto style : {skin::normal,skin::disabled,skin::selected,skin::pressed}) {
        auto left=skin::panel(bg,resume,10,11,style);
        auto right=skin::panel(bg,resume,161,11,style);
        assert(left==right && left!=bg && left!=style.top[0]);
        assert(skin::panel(bg,resume,6,11,style)==bg);
    }
    // A diagonal highlight should interpolate between adjacent bevel bands.
    auto diagonal=skin::panel(bg,resume,9,14,skin::normal);
    assert(diagonal>skin::normal.top[1] && diagonal<skin::normal.top[2]);

    // Sample the face, bevel and disabled panels separately from the text.
    assert(skin::pixel(Menu::Pause,80,15)==0xf9faf9ff);
    assert(skin::pixel(Menu::Pause,80,30)==0xd2d6d2ff);
    assert(skin::pixel(Menu::Pause,80,30,{Action::Resume})==0x27d257ff);
    assert(skin::pixel(Menu::Pause,80,11,{Action::Resume})==0xc8ffc8ff);
    assert(skin::pixel(Menu::Pause,80,30,{Action::Resume,true})==0xffffffff);
    assert(skin::pixel(Menu::Pause,80,12,{Action::Resume,true})==0x27d257ff);
    assert(skin::pixel(Menu::Pause,80,203,{Action::Resume})==0xd2d6d2ff);
    assert(skin::pixel(Menu::Pause,80,120)==0xd2d6d2ff);
    assert(skin::pixel(Menu::Pause,220,15)==0x849c84ff);
    assert(skin::pixel(Menu::Pause,220,20,{Action::Load},true)==0x27d257ff);
    assert(skin::pixel(Menu::Pause,220,85)==0x859d85ff);
}
