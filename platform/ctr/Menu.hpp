#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace p8 {
enum class Menu { Play, Pause, ConfirmReset };
struct Box {
    int x,y,w,h;
    constexpr bool contains(int px,int py) const {
        return px>=x && px<x+w && py>=y && py<y+h;
    }
};
constexpr Box resume{6,11,160,52}, resetGame{6,177,160,52};
constexpr Box cancel{26,133,130,46}, confirm{164,133,130,46};

enum class Action { None, Resume, Reset, Cancel, Confirm };
constexpr Action hit(Menu menu,int x,int y) {
    if (menu==Menu::Pause) {
        if (resume.contains(x,y)) return Action::Resume;
        if (resetGame.contains(x,y)) return Action::Reset;
    } else if (menu==Menu::ConfirmReset) {
        if (cancel.contains(x,y)) return Action::Cancel;
        if (confirm.contains(x,y)) return Action::Confirm;
    }
    return Action::None;
}

struct Focus {
    Action selected=Action::None;
    bool pressed=false;
    constexpr bool highlighted(Action action) const { return !pressed && selected==action; }
    constexpr bool operator!=(Focus other) const {
        return selected!=other.selected || pressed!=other.pressed;
    }
};

struct MenuInput {
    Focus focus{Action::Resume};
    bool stylus=false;

    // Direction bits use the same left/right/up/down order as the cartridge.
    Action update(Menu menu,unsigned directions,bool aDown,bool aHeld,bool back,
                  bool touchDown,bool touching,Action under) {
        if (back) {
            focus.pressed=false;
            return menu==Menu::Pause ? Action::Resume : Action::Cancel;
        }
        if (focus.pressed) {
            if (stylus && touching && under!=focus.selected) {
                focus.pressed=false;
                return Action::None;
            }
            if (stylus ? touching : aHeld) return Action::None;
            focus.pressed=false;
            return focus.selected;
        }
        if (touchDown && under!=Action::None) {
            focus={under,true};
            stylus=true;
        } else if (!touching) {
            if (menu==Menu::Pause) {
                if (directions&4) focus.selected=Action::Resume;
                else if (directions&8) focus.selected=Action::Reset;
            } else {
                if (directions&1) focus.selected=Action::Cancel;
                else if (directions&2) focus.selected=Action::Confirm;
            }
            if (aDown) {
                stylus=false;
                focus.pressed=true;
            }
        }
        return Action::None;
    }
};

constexpr float menuOpacity(double elapsed) {
    return float(std::clamp(elapsed / 0.200, 0.0, 1.0));
}

namespace skin {
// RGB values are stored in the high bytes of the GPU's RGBA8 format.
inline uint32_t mix(uint32_t a,uint32_t b,int weight,bool roundNearest=false) {
    uint32_t out=255;
    for (int s : {8,16,24})
        out |= ((((a>>s)&255)*(255-weight)+((b>>s)&255)*weight+(roundNearest ? 127 : 0))/255)<<s;
    return out;
}
// LA4 luminance encodes the shadow as well as the foreground. The low
// nibble controls coverage independently, including on the shadow edges.
inline uint32_t iconPixel(uint8_t la,bool highlighted,unsigned row,unsigned size) {
    uint32_t dark=0x329632ff, light=0xf0fff0ff;
    if (!highlighted) {
        // The green tint brightens down the icon. Sample at pixel centers.
        float g=140.625f+59.375f*(row+.5f)/size;
        dark=(uint32_t(g*.5f+.5f)<<16) | 255;
        light=(uint32_t(g+.5f)<<16) | (uint32_t(g*.25f+.5f)<<8) | 255;
    }
    auto color=mix(dark,light,(la>>4)*17,true);
    return (color&0xffffff00u) | ((la&15)*17);
}
// Six samples from the rim toward the face. The upper bevel catches
// light, while the lower lip is shaded even on an enabled button.
struct Bevel {
    uint32_t top[6], side[6], bottom[6], face;
};
constexpr Bevel normal{
    {0x324632ff,0x808c80ff,0xd5d9d5ff,0xeceeecff,0xf9faf9ff,0xe5e8e5ff},
    {0x324632ff,0x324632ff,0x9ca69cff,0xccd1ccff,0xd1d6d1ff,0xd2d6d2ff},
    {0x354935ff,0x596959ff,0x7e8b7eff,0x8b978bff,0xaab2aaff,0xc7ccc7ff},
    0xd2d6d2ff};
constexpr Bevel disabled{
    {0x597559ff,0x6a846aff,0x7c957cff,0x819981ff,0x849c84ff,0x7f987fff},
    {0x597559ff,0x597559ff,0x708a70ff,0x7a937aff,0x7b947bff,0x7b947bff},
    {0x597659ff,0x617c61ff,0x698469ff,0x6c876cff,0x738c73ff,0x799279ff},
    0x7b947bff};
constexpr Bevel selected{
    {0xc8ffc8ff,0xbcf7bfff,0x76ea8fff,0x37ed66ff,0x31f962ff,0x2ce55cff},
    {0xade4b2ff,0xc8ffc8ff,0xc8ffc8ff,0xb2f8b8ff,0x3dd866ff,0x27d257ff},
    {0xc8ffc8ff,0xbcf4beff,0x6cbd82ff,0x22934cff,0x1daa4bff,0x24c754ff},
    0x27d257ff};
constexpr Bevel pressed{
    {0x27d257ff,0x27d257ff,0x27d257ff,0x27d257ff,0x9befadff,0xffffffff},
    {0x27d257ff,0x27d257ff,0x27d257ff,0x27d257ff,0x9befadff,0xffffffff},
    {0x27d257ff,0x27d257ff,0x27d257ff,0x27d257ff,0x9befadff,0xffffffff},
    0xffffffff};
inline const Bevel& buttonStyle(Focus focus,Action action) {
    if (focus.selected!=action) return normal;
    return focus.pressed ? pressed : selected;
}
inline uint32_t shade(const uint32_t* ramp,uint32_t face,float depth) {
    float pos=std::max(0.f,depth-.5f);
    int i=int(pos);
    if (i>=6) return face;
    return mix(ramp[i],i==5 ? face : ramp[i+1],int((pos-i)*255+.5f));
}

// Supersample only the small curved regions. Blend the two bevel ramps
// by the surface normal so the highlight turns smoothly around the arc.
inline uint32_t corner(uint32_t bg,int dx,int dy,bool lower,const Bevel& style) {
    unsigned red=0,green=0,blue=0;
    for (int j=0;j<4;++j) for (int i=0;i<4;++i) {
        float x=7-dx-(i+.5f)/4, y=7-dy-(j+.5f)/4;
        float d2=x*x+y*y;
        float depth=7-std::sqrt(d2);
        uint32_t color=bg;
        if (depth>=0) {
            auto side=shade(style.side,style.face,depth);
            auto cap=shade(lower ? style.bottom : style.top,style.face,depth);
            color=mix(side,cap,int(255*y*y/d2+.5f));
        } else if (lower && depth>=-1) {
            color=mix(bg,style.bottom[0],int(255*y*y/d2));
        }
        red+=color>>24;
        green+=(color>>16)&255;
        blue+=(color>>8)&255;
    }
    return ((red+8)/16<<24) | ((green+8)/16<<16) | ((blue+8)/16<<8) | 255;
}
inline uint32_t panel(uint32_t bg,Box r,int x,int y,const Bevel& style) {
    int dx=std::min(x-r.x,r.x+r.w-1-x), dy=std::min(y-r.y,r.y+r.h-1-y);
    if (dx<0 || y<r.y || dy < -1) return bg;
    bool lower=y>=r.y+r.h/2;
    if (dx<7 && dy<7) return corner(bg,dx,dy,lower,style);
    if (dy<0) return style.bottom[0];
    int edge=std::min(dx,dy);
    if (edge>=6) return style.face;
    return (dx<dy ? style.side : (lower ? style.bottom : style.top))[edge];
}
inline uint32_t pixel(Menu menu,int x,int y,Focus focus={}) {
    if (menu==Menu::Play) {
        float side=std::min(x,319-x)/16.f;
        float end=std::min(y,218-y)/18.f;
        auto fade=[](float v) { v=std::clamp(.2f+.8f*v,0.f,1.f); return v*v*(3-2*v); };
        unsigned gray=unsigned(31*fade(side)*fade(end)+.5f);
        return gray*0x01010100u+255;
    }
    // Three checker pairs per 32 pixels, with filtered transitions.
    int u=x%32, v=(y+3)%32;
    auto axis=[](int n) { return n==5 || n==10 || n==21 || n==26 ? 0 : ((n*3/16)&1) ? 1 : -1; };
    int contrast=axis(u)*axis(v);
    uint32_t c=contrast==0 ? 0x889f88ff : contrast>0 ? 0x779277ff : 0x99ad99ff;
    int border=std::min({x,y,319-x,239-y});
    if (border<36) c=mix(c,0x627862ff,120-border*3);
    c=panel(c,resume,x,y,buttonStyle(focus,Action::Resume));
    c=panel(c,resetGame,x,y,buttonStyle(focus,Action::Reset));
    c=panel(c,{6,72,160,95},x,y,normal);
    c=panel(c,{174,11,140,218},x,y,disabled);
    if (Box{184,44,120,110}.contains(x,y)) {
        constexpr uint32_t inset[]={0x789278ff,0x6d886dff,0x6a856aff,
                                   0x617d61ff,0x637f63ff,0x7a937aff,0x859d85ff};
        c=inset[std::min({x-184,303-x,y-44,153-y,6})];
    }
    if (menu==Menu::ConfirmReset) {
        c=mix(c,0x000000ff,155);
        c=panel(c,{12,53,296,138},x,y,normal);
        c=panel(c,cancel,x,y,buttonStyle(focus,Action::Cancel));
        c=panel(c,confirm,x,y,buttonStyle(focus,Action::Confirm));
    }
    return c;
}
}
}
