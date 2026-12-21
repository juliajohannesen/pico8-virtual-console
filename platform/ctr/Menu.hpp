#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace p8 {
enum class Menu { Play, Pause, ConfirmReset, ConfirmSave, ConfirmLoad, Saved, Loaded, Loading, Error };
constexpr bool isConfirmation(Menu menu) {
    return menu==Menu::ConfirmReset || menu==Menu::ConfirmSave || menu==Menu::ConfirmLoad;
}

struct Box {
    int x,y,w,h;
    constexpr bool contains(int px,int py) const {
        return px>=x && px<x+w && py>=y && py<y+h;
    }
};
constexpr Box resume{6,11,160,52}, resetGame{6,177,160,52};
constexpr Box createPoint{6,72,160,95}, loadPoint{174,11,140,218};
constexpr Box dialog{20,19,280,201};
constexpr Box cancel{20,178,140,42}, confirm{160,178,140,42}, footer{20,178,280,42};
constexpr Box savedImage{120,59,80,72}, loadImage{33,65,68,62}, slotImage{188,49,112,101};
constexpr Box progressBar{40,118,240,16};

enum class Action { None, Resume, Reset, Save, Load, Cancel, Confirm };
constexpr Action hit(Menu menu,int x,int y,bool available=false) {
    if (menu==Menu::Pause) {
        if (resume.contains(x,y)) return Action::Resume;
        if (createPoint.contains(x,y)) return Action::Save;
        if (available && loadPoint.contains(x,y)) return Action::Load;
        if (resetGame.contains(x,y)) return Action::Reset;
    } else if (isConfirmation(menu)) {
        if (cancel.contains(x,y)) return Action::Cancel;
        if (confirm.contains(x,y)) return Action::Confirm;
    } else if (menu!=Menu::Play && footer.contains(x,y)) return Action::Cancel;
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
                  bool touchDown,bool touching,Action under,bool available=false) {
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
                if ((directions&2) && available) focus.selected=Action::Load;
                else if (focus.selected==Action::Load) {
                    if (directions&1) focus.selected=Action::Save;
                } else if (directions&4) {
                    focus.selected=focus.selected==Action::Reset ? Action::Save : Action::Resume;
                } else if (directions&8) {
                    focus.selected=focus.selected==Action::Resume ? Action::Save : Action::Reset;
                }
            }
            if (aDown) {
                if (menu!=Menu::Pause)
                    focus.selected=isConfirmation(menu) ? Action::Confirm : Action::Cancel;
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
constexpr int progressWidth(float progress) {
    return int(std::clamp(progress,0.f,1.f)*(progressBar.w-4)+.5f);
}

// Resume lifts the pause shade. Reset instead hides the old frame completely
// before replacing the cartridge state, then reveals the new frame.
constexpr unsigned pauseShade(float opacity) {
    return unsigned(155*opacity+.5f);
}
constexpr unsigned resetShade(float from,float progress) {
    return unsigned(from+(255-from)*progress+.5f);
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
// The restore dialogs use full-width horizontal bands at native resolution.
inline uint32_t dialogPixel(Menu menu,int x,int y,uint32_t bg,Focus focus) {
    int dx=std::min(x-dialog.x,dialog.x+dialog.w-1-x);
    int dy=std::min(y-dialog.y,dialog.y+dialog.h-1-y);
    int distance=std::max(-dx,-dy);
    uint32_t behind=mix(bg,0x001800ff,85);
    if (distance<12) behind=mix(behind,0x001800ff,(12-std::max(0,distance))*8);
    if (distance>0) return behind;
    uint32_t color;
    if (y<49) {
        color=mix(0x3e7646ff,0x91a491ff,(y-19)*255/29,true);
    } else if (y<178) {
        // Alternating half-tiles point up for loading and down for saving.
        bool up=menu==Menu::ConfirmLoad || menu==Menu::Loaded || menu==Menu::Loading;
        int row=up ? (menu==Menu::ConfirmLoad ? 177 : 186)-y :
                     y-(menu==Menu::Saved ? 43 : 48);
        int col=(x+((row/8)&1)*8)%16;
        // Antialiased half-widths of the symmetric 8x6 motifs.
        constexpr int down[][4]={{18,26,26,26},{1,24,26,26},{0,9,26,26},
                                 {0,0,18,26},{0,0,1,24},{0,0,0,9}};
        constexpr int upward[][4]={{14,26,26,26},{0,22,26,26},{0,5,26,26},
                                   {0,0,14,26},{0,0,0,23},{0,0,0,5}};
        int coverage=0;
        if (col<8 && row%8<6) {
            int u=std::min(col,7-col), v=row%8;
            coverage=up ? upward[v][u] : down[v][u];
        }
        color=mix(0xfefefeff,0xe4ede4ff,coverage*255/26,true);
    } else {
        static constexpr uint8_t bands[][2]={
            {140,140},{140,140},{255,255},{229,239},{223,236},{223,236},
            {219,233},{212,229},{208,225},{208,225},{207,225},{206,225},
            {206,224},{205,223},{203,222},{202,220},{201,218},{199,217},
            {198,216},{197,215},{196,215},{195,214},{195,213},{195,213},
            {194,213},{195,214},{195,214},{196,215},{196,216},{197,216},
            {197,216},{197,217},{198,217},{198,217},{198,217},{197,217},
            {189,207},{179,194},{167,179},{167,179},{191,203},{234,238}
        };
        static_assert(sizeof bands/sizeof *bands==footer.h);
        auto band=bands[y-footer.y];
        color=uint32_t(band[0])*0x01000100u+(uint32_t(band[1])<<16)+255;
        if (focus.pressed && focus.selected==hit(menu,x,y))
            color=mix(color,0x78b478ff,130);
        if (isConfirmation(menu) && y>=180) {
            if (x==159 || x==160) color=0x8c8c8cff;
            if (x==161) color=0xffffffff;
        }
        if (dx<2) color=mix(color,0xffffffff,95);
    }
    if (dx<6 && dy<6) {
        float a=5.5f-dx,b=5.5f-dy;
        return mix(behind,color,int(255*std::clamp(6.5f-std::sqrt(a*a+b*b),0.f,1.f)));
    }
    return color;
}
inline uint32_t frame(uint32_t bg,Box image,int x,int y) {
    int edge=std::max({image.x-x,x-image.x-image.w+1,image.y-y,y-image.y-image.h+1});
    constexpr uint32_t border[]={0x808080ff,0x828282ff,0xa2a2a2ff,0xacacacff,0xdbdbdbff,0xfafafaff};
    return edge<0 || edge>5 ? bg : border[edge];
}
inline uint32_t pixel(Menu menu,int x,int y,Focus focus={},bool available=false) {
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
    if (menu!=Menu::Pause) {
        c=dialogPixel(menu,x,y,c,focus);
        if (menu==Menu::Saved) c=frame(c,savedImage,x,y);
        if (menu==Menu::ConfirmLoad) c=frame(c,loadImage,x,y);
        return c;
    }
    c=panel(c,resume,x,y,buttonStyle(focus,Action::Resume));
    c=panel(c,resetGame,x,y,buttonStyle(focus,Action::Reset));
    c=panel(c,createPoint,x,y,buttonStyle(focus,Action::Save));
    c=panel(c,loadPoint,x,y,available ? buttonStyle(focus,Action::Load) : disabled);
    if (available) return frame(c,slotImage,x,y);
    if (Box{184,44,120,110}.contains(x,y)) {
        constexpr uint32_t inset[]={0x789278ff,0x6d886dff,0x6a856aff,
                                   0x617d61ff,0x637f63ff,0x7a937aff,0x859d85ff};
        c=inset[std::min({x-184,303-x,y-44,153-y,6})];
    }
    return c;
}
}
}
