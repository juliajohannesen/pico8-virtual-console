#include "Display.hpp"
#include <cstdio>
#include <ctime>
#include <cstring>
#include "core/Machine.hpp"
#include "core/RestorePoint.hpp"

namespace p8 {
static void fillBackground(C3D_Tex& tex,Menu menu,Focus focus,bool available=false) {
    auto dst=static_cast<uint32_t*>(tex.data);
    for (unsigned y=0;y<240;++y) {
        unsigned row=(y/8)*4096+(y&1)*2+(y&2)*4+(y&4)*8;
        for (unsigned x=0;x<320;++x) {
            unsigned offset=row+(x/8)*64+(x&1)+(x&2)*2+(x&4)*4;
            dst[offset]=skin::pixel(menu,x,y,focus,available);
        }
    }
    C3D_TexFlush(&tex);
}

bool Display::init() {
    gpu = C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    if (!gpu) return false;
    scene = C2D_Init(512);
    if (!scene) return false;
    C2D_Prepare();
    target = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    glyphs = C2D_TextBufNew(512);
    if (!bottom || !glyphs || !target || !C3D_TexInit(&texture,128,128,GPU_RGBA8)) return false;
    C3D_TexSetFilter(&texture,GPU_NEAREST,GPU_NEAREST);
    if (!C3D_TexInit(&background,512,256,GPU_RGBA8)) return false;
    C3D_TexSetFilter(&background,GPU_NEAREST,GPU_NEAREST);
    if (!C3D_TexInit(&idle,512,256,GPU_RGBA8)) return false;
    C3D_TexSetFilter(&idle,GPU_NEAREST,GPU_NEAREST);
    fillBackground(idle,Menu::Play,{});
    // Prepare the initial menu before the first timed transition.
    fillBackground(background,Menu::Pause,cachedFocus);
    cached=Menu::Pause;
    if (!C3D_TexInit(&preview,128,128,GPU_RGBA8)) return false;
    C3D_TexSetFilter(&preview,GPU_NEAREST,GPU_LINEAR);
    const char* names[] = {"resume","reset","save"};
    for (int i=0;i<3;++i) {
        char path[64];
        std::snprintf(path,sizeof path,"romfs:/game/icon_%s_00.bclim",names[i]);
        auto* file = std::fopen(path,"rb");
        if (!file) continue;
        unsigned size = i ? 64 : 32;
        unsigned char pixels[4096], footer[40];
        if (std::fread(pixels,1,size*size,file)==size*size &&
            std::fread(footer,1,sizeof footer,file)==sizeof footer &&
            !std::memcmp(footer,"CLIM",4) && footer[28]==size && footer[30]==size &&
            footer[32]==2 && C3D_TexInit(&icons[i],size,size,GPU_RGBA8)) {
            auto dst=static_cast<uint32_t*>(icons[i].data);
            for (unsigned j=0;j<size*size;++j) {
                // Row within each 8x8 Morton tile uses bits 1, 3 and 5.
                unsigned row=(j/(size*8))*8 + ((j>>1)&1) + ((j>>2)&2) + ((j>>3)&4);
                dst[j]=skin::iconPixel(pixels[j],false,row,size);
            }
            C3D_TexFlush(&icons[i]);
            if (C3D_TexInit(&selectedIcons[i],size,size,GPU_RGBA8)) {
                auto selected=static_cast<uint32_t*>(selectedIcons[i].data);
                for (unsigned j=0;j<size*size;++j)
                    selected[j]=skin::iconPixel(pixels[j],true,0,size);
                C3D_TexFlush(&selectedIcons[i]);
            }
        }
        std::fclose(file);
    }
    return true;
}

static void expand(C3D_Tex& texture,const uint8_t* screen,const uint8_t* palette) {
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
    uint32_t mapped[16];
    for (int i=0;i<16;++i) {
        uint8_t index=palette[i];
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

void Display::upload(Machine& machine) {
    uint8_t palette[16];
    for (int i=0;i<16;++i) palette[i]=machine.peek(0x5f10+i);
    expand(texture,machine.screen(),palette);
}

void Display::setPreview(const RestorePoint& point) {
    available=point.available();
    if (available) {
        expand(preview,point.screen.data(),point.palette.data());
        date[0]=timestamp[0]=0;
        std::time_t saved=point.timestamp();
        if (saved>0) {
            if (auto tm=std::localtime(&saved)) {
                std::strftime(date,sizeof date,"%m/%d/%Y",tm);
                std::strftime(timestamp,sizeof timestamp,"%m/%d/%Y (%H:%M)",tm);
            }
        }
    }
    cached=Menu::Play;
}

// The bottom framebuffer stays visible between UI changes.
void Display::drawBottom(Menu menu, const char* stats, bool noAudio, Focus focus, float opacity,
                         float progress) {
    C2D_TargetClear(bottom,C2D_Color32(18,35,74,255));
    C2D_SceneBegin(bottom);
    if (menu!=Menu::Play && (cached!=menu || cachedFocus!=focus)) {
        fillBackground(background,menu,focus,available);
        cached=menu;
        cachedFocus=focus;
    }
    static const Tex3DS_SubTexture area{320,240,0,1,320.f/512,1-240.f/256};
    C2D_DrawImageAt({menu==Menu::Play ? &idle : &background,&area},0,0,0);
    C2D_TextBufClear(glyphs);
    auto label = [&](const char* message, float y, float scale, float maxWidth, u32 color, float x = 160) {
        C2D_Text text;
        C2D_TextParse(&text,glyphs,message);
        C2D_TextOptimize(&text);
        float width, height;
        C2D_TextGetDimensions(&text,scale,scale,&width,&height);
        float sx = width > maxWidth ? scale*maxWidth/width : scale;
        C2D_DrawText(&text,C2D_AlignCenter | C2D_WithColor,x,y-height/2,0,sx,scale,color);
    };
    const u32 blue = C2D_Color32(129,173,221,255);
    const u32 white = C2D_Color32(255,255,255,255);
    const u32 ink = C2D_Color32(31,49,31,255);
    const u32 muted = C2D_Color32(81,110,81,255);
    auto buttonLabel=[&](const char* text,float x,float y,float scale,float width,Action action) {
        const bool active=action!=Action::None && focus.highlighted(action);
        const float offset=active ? 1.f : -1.f;
        label(text,y-offset,scale,width,active ? C2D_Color32(50,150,50,255) : white,x);
        label(text,y+offset,scale,width,active ? C2D_Color32(226,255,226,255) : ink,x);
    };
    auto thumbnail=[&](Box box) {
        static const Tex3DS_SubTexture full{128,128,0,1,1,0};
        // Preserve the square PICO-8 framebuffer inside the VC preview frame.
        C2D_DrawRectSolid(box.x,box.y,0,box.w,box.h,C2D_Color32(0,0,0,255));
        float scale=box.h/128.f;
        C2D_DrawImageAt({&preview,&full},box.x+(box.w-box.h)/2,box.y,0,nullptr,scale,scale);
    };
    if (menu!=Menu::Play && menu!=Menu::Pause) {
        const u32 black=C2D_Color32(0,0,0,255);
        const char* title=menu==Menu::ConfirmReset ? "Reset" :
            menu==Menu::ConfirmSave || menu==Menu::Saved ? "Create Restore Point" :
            menu==Menu::Error ? "Restore Point" : "Load Restore Point";
        label(title,33,.46f,264,white);
        if (menu==Menu::ConfirmSave) {
            label(available ? "Replace the existing restore\npoint with your current\ngame progress?" :
                  "Create a restore point\nfor your game progress and\nin-game save data now?",
                  110,.56f,263,black);
        } else if (menu==Menu::Saved) {
            thumbnail(savedImage);
            label("Restore point created.",156,.56f,260,black);
        } else if (menu==Menu::ConfirmLoad) {
            thumbnail(loadImage);
            label(timestamp,86,.51f,180,black,198);
            label("Load this restore point?",104,.51f,180,black,198);
            label("Current game progress (including\nin-game save data) will be replaced.",
                  153,.47f,264,C2D_Color32(255,102,0,255));
        } else if (menu==Menu::Loaded) {
            label("Restore point loaded.",112,.56f,260,black);
        } else if (menu==Menu::ConfirmReset) {
            label("Reset the game?\nUnsaved progress will be lost.",111,.54f,264,black);
        } else if (menu==Menu::Loading) {
            label(stats,96,.49f,264,black);
            const int x=progressBar.x, y=progressBar.y, w=progressBar.w, h=progressBar.h;
            C2D_DrawRectSolid(x,y,0,w,h,C2D_Color32(62,118,70,255));
            C2D_DrawRectSolid(x+1,y+1,0,w-2,h-2,C2D_Color32(178,198,178,255));
            C2D_DrawRectSolid(x+1,y+1,0,w-2,1,C2D_Color32(120,146,120,255));
            C2D_DrawRectSolid(x+1,y+h-2,0,w-2,1,C2D_Color32(219,230,219,255));
            int filled=progressWidth(progress);
            if (filled>0) {
                int fx=x+2, fy=y+2, fh=h-4;
                C2D_DrawRectSolid(fx,fy,0,filled,fh,C2D_Color32(39,210,87,255));
                C2D_DrawRectSolid(fx,fy,0,filled,2,C2D_Color32(155,239,173,255));
                C2D_DrawRectSolid(fx,fy+fh-2,0,filled,2,C2D_Color32(29,170,75,255));
            }
        } else {
            label(stats,110,.49f,264,black);
        }
        auto key=[&](const char* text,float x,float width,Action action) {
            float y=focus.pressed && focus.selected==action ? 201 : 199;
            label(text,y+2,.69f,width,white,x);
            label(text,y,.69f,width,C2D_Color32(55,55,55,255),x);
        };
        if (isConfirmation(menu)) {
            key("\uE001 No",90,128,Action::Cancel);
            key("\uE000 Yes",230,128,Action::Confirm);
        } else {
            key(menu==Menu::Loading ? "\uE001 Cancel" : "\uE000 Virtual Console Menu",
                160,266,Action::Cancel);
        }
    } else if (menu==Menu::Pause) {
        static const Tex3DS_SubTexture small{32,32,0,1,1,0}, large{64,64,0,1,1,0};
        auto iconFor=[&](int i,Action action) {
            return focus.highlighted(action) && selectedIcons[i].data ? &selectedIcons[i] : &icons[i];
        };
        if (icons[0].data) C2D_DrawImageAt({iconFor(0,Action::Resume),&small},11,19,0);
        if (icons[1].data) C2D_DrawImageAt({iconFor(1,Action::Reset),&large},-1,171,0);
        if (icons[2].data) C2D_DrawImageAt({iconFor(2,Action::Save),&large},-2,85,0);
        buttonLabel("Resume Game",icons[0].data ? 103 : 86,37,.56f,108,Action::Resume);
        buttonLabel("Reset",icons[1].data ? 103 : 86,203,.56f,108,Action::Reset);
        buttonLabel("Create\nRestore Point",icons[2].data ? 102 : 86,120,.55f,110,Action::Save);
        if (available) {
            thumbnail(slotImage);
            label(date,31,.46f,122,focus.highlighted(Action::Load) ? white :
                  C2D_Color32(123,148,123,255),244);
            buttonLabel("Load\nRestore Point",244,187,.55f,115,Action::Load);
        } else label("Load\nRestore Point",187,.55f,115,muted,244);
    } else if (menu==Menu::Play && stats) {
        label(stats,103,.41f,300,white);
        label(envIsHomebrew() ? "Y: Hide stats     START: Exit" : "Y: Hide stats",202,.39f,300,blue);
    }
    if ((menu==Menu::Play && !stats) || opacity<1) {
        unsigned alpha=255;
        if (opacity<1) {
            alpha=unsigned(255*(1-opacity)+.5f);
            C2D_ImageTint tint;
            C2D_PlainImageTint(&tint,C2D_Color32(255,255,255,alpha),0);
            C2D_DrawImageAt({&idle,&area},0,0,0,&tint);
        }
        const u32 gray=C2D_Color32(80,80,80,alpha);
        label("Tap the Touch Screen to go",99,.54f,220,gray);
        label("to the Virtual Console menu.",118,.54f,224,gray);
        label("\uE073: Return to HOME Menu",223,.54f,207,C2D_Color32(49,49,49,alpha));
    }
    if (noAudio && menu==Menu::Play) label("Audio unavailable: check dspfirm.cdc",178,.35f,300,blue);
}

void Display::present(unsigned shade) {
    static const Tex3DS_SubTexture rect{128,128,0,1,1,0};
    C2D_TargetClear(target,C2D_Color32(0,0,0,255));
    C2D_SceneBegin(target);
    C2D_DrawImageAt({&texture,&rect},80,0,0,nullptr,240.f/128,240.f/128);
    if (shade) C2D_DrawRectSolid(0,0,0,400,240,C2D_Color32(0,0,0,shade));
    C3D_FrameEnd(0);
}

Display::~Display() {
    for (auto& icon : selectedIcons) if (icon.data) C3D_TexDelete(&icon);
    for (auto& icon : icons) if (icon.data) C3D_TexDelete(&icon);
    if (preview.data) C3D_TexDelete(&preview);
    if (idle.data) C3D_TexDelete(&idle);
    if (background.data) C3D_TexDelete(&background);
    if (glyphs) C2D_TextBufDelete(glyphs);
    if (texture.data) C3D_TexDelete(&texture);
    if (scene) C2D_Fini();
    if (gpu) C3D_Fini();
}
}
