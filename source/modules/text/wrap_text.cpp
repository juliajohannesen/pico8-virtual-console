#include "Text.hpp"
#include "Symbols.hpp"
#include "modules/audio/Audio.hpp"
#include "modules/graphics/Graphics.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <lua.h>
#include <lauxlib.h>

namespace p8 {
namespace {
// 3x5 typeface, one octal digit per row, ASCII space through tilde.
constexpr unsigned glyphs[] = {
    000000, 022202, 055000, 057575, 036726, 051245, 025253, 022000,
    012421, 042124, 005250, 002720, 000024, 000700, 000002, 011244,
    075557, 026227, 071247, 071317, 055711, 074617, 034757, 071122,
    075757, 075716, 002020, 002024, 012421, 007070, 042124, 071202,
    025743, 025755, 065656, 034443, 065556, 074647, 074644, 034553,
    055755, 072227, 011152, 055655, 044447, 057755, 057555, 025552,
    065644, 025573, 065655, 034216, 072222, 055557, 055552, 055775,
    055255, 055222, 071247, 064446, 044211, 031113, 025000, 000007,
    042000, 025755, 065656, 034443, 065556, 074647, 074644, 034553,
    055755, 072227, 011152, 055655, 044447, 057755, 057555, 025552,
    065644, 025573, 065655, 034216, 072222, 055557, 055552, 055775,
    055255, 055222, 071247, 032423, 022222, 062126, 003500,
};
Text& text(lua_State* L) {
    return *static_cast<Text*>(lua_touserdata(L,lua_upvalueindex(1)));
}
int coord(lua_State* L,int arg) {
    double n=double(luaL_checknumber(L,arg));
    if (!std::isfinite(n)) luaL_error(L,"invalid text argument");
    return int(std::clamp(std::floor(n),-1e7,1e7));
}
int cursor(lua_State* L) {
    auto& t=text(L);
    auto& m=t.graphics.mem;
    int x=coord(L,1), y=coord(L,2);
    if (!lua_isnoneornil(L,3)) m.write(0x5f25,coord(L,3));
    lua_pushinteger(L,m.read(0x5f26));
    lua_pushinteger(L,m.read(0x5f27));
    m.write(0x5f26,x);
    m.write(0x5f27,y);
    t.margin=x;
    return 2;
}

// Parameters extend hexadecimal: 'g' is 16 and so on.
int parameter(unsigned char c) {
    return c>='a' ? c-'a'+10 : c>='0' && c<='9' ? c-'0' : c>='A' && c<='Z' ? c-'A'+10 : 0;
}

// Everything needed to continue after a delay. No pointers, so the copy
// kept by a waiting cart survives a restore point.
struct Printer {
    size_t next=0;
    int x=0, y=0, homeX=0, homeY=0, right=0;
    int width=4, wideWidth=8, height=6, line=0, last=4;
    int tab=16, wrap=0, offsetX=0, offsetY=0;
    int background=0, outline=0, outlineColor=0, repeat=1;
    int wait=0, delay=0, decorX=0, decorY=0;
    bool scroll=false, newline=false, padding=true, wide=false, tall=false, stripey=false;
    bool solid=false, invert=false, custom=false, underline=false, hollow=false, decorating=false;

    void font(const Memory& m,bool alternate) {
        custom=alternate;
        width=custom ? m.read(0x5600) : 4;
        wideWidth=custom ? m.read(0x5601) : 8;
        height=custom ? m.read(0x5602) : 6;
        if (custom && m.read(0x5606)) tab=m.read(0x5606);
    }
    // Attributes a cart has made the default at 0x5f58..0x5f5b.
    void defaults(const Memory& m) {
        int flags=m.read(0x5f58);
        if (!(flags&1)) return;
        font(m,flags&0x80);
        padding=flags&2; wide=flags&4; tall=flags&8;
        solid=flags&0x10; invert=flags&0x20; stripey=flags&0x40;
        auto nibble=[&](int address,int shift) { return (m.read(address)>>shift)&15; };
        if (int n=nibble(0x5f59,0)) width=n;
        if (int n=nibble(0x5f59,4)) height=n;
        if (int n=nibble(0x5f5a,0)) wideWidth=n;
        if (int n=nibble(0x5f5a,4)) tab=n*4;
        offsetX=nibble(0x5f5b,0);
        offsetY=nibble(0x5f5b,4);
    }
    // Rows of eight pixels, low byte first.
    void draw(Graphics& g,uint64_t glyph,int w,int h,bool raw) {
        auto& m=g.mem;
        const int sx=wide ? 2 : 1, sy=tall ? 2 : 1;
        const int cellW=w*sx, cellH=h*sy;
        if (wrap && x+cellW>wrap) { x=homeX; y+=std::max(line,height*sy); line=0; }
        line=std::max(line,cellH);
        while (scroll && y+cellH>128 && cellH<=128 && !(m.read(0x5f36)&64)) {
            std::memmove(m.screen(),m.screen()+384,8192-384);
            g.rectfill(0,122,127,127,0);
            y-=6;
        }
        const int left=x+offsetX, top=y+offsetY, pad=padding && !raw ? 1 : 0, color=g.pen();
        auto lit=[&](int px,int py) {
            return px>=0 && py>=0 && px<std::min(w,8) && py<std::min(h,8) && (glyph>>(py*8+px)&1);
        };
        auto cell=[&](auto&& visit) {
            for (int dy=-pad;dy<h;++dy) for (int dx=-pad;dx<w;++dx)
                for (int j=0;j<sy;++j) for (int i=0;i<sx;++i)
                    visit(left+dx*sx+i,top+dy*sy+j,lit(dx,dy)!=invert && !(stripey && (i || j)));
        };
        if (solid) cell([&](int px,int py,bool on) { if (!on) g.textPixel(px,py,background); });
        if (outline) {
            auto stroke=[&](int px,int py) {
                px-=left; py-=top;
                return px>=0 && py>=0 && lit(px/sx,py/sy);
            };
            cell([&](int px,int py,bool on) {
                if (!on) return;
                for (int bit=0;bit<8;++bit) if (outline>>bit&1) {
                    int n=bit+(bit>3), ox=px+n%3-1, oy=py+n/3-1;
                    if (!hollow || !stroke(ox,oy)) g.textPixel(ox,oy,outlineColor);
                }
            });
        }
        if (!hollow || !outline) cell([&](int px,int py,bool on) { if (on) g.textPixel(px,py,color); });
        if (underline) for (int i=-pad*sx;i<cellW;++i) g.textPixel(left+i,top+cellH-1,color);
        last=cellW;
        x+=cellW;
        right=std::max(right,x);
        if (decorating) { x=decorX; y=decorY; decorating=false; }
    }
    void character(Graphics& g,unsigned c) {
        auto& m=g.mem;
        int w=c<128 ? width : wideWidth, dx=0, dy=0;
        uint64_t glyph=0;
        if (custom) {
            for (int i=0;i<8;++i) glyph|=uint64_t(m.read(0x5600+c*8+i))<<(i*8);
            dx=int8_t(m.read(0x5603));
            dy=int8_t(m.read(0x5604));
            if (m.read(0x5605)&1) {
                int adjust=m.read(0x5600+c/2)>>(c&1)*4;
                w+=((adjust&7)^4)-4;
                if (adjust&8) --dy;
            }
        } else if (c>=32 && c<127) {
            for (int row=0;row<5;++row) for (int i=0;i<3;++i)
                if (glyphs[c-32]&(1u<<(14-row*3-i))) glyph|=uint64_t(1)<<(row*8+i);
        } else glyph=c<32 ? symbolsLow[c-16] : symbolsHigh[c-127];
        offsetX+=dx; offsetY+=dy;
        draw(g,glyph,std::max(0,w),height,false);
        offsetX-=dx; offsetY-=dy;
    }
};

// "\a" writes notes to an SFX slot, then plays it on a free channel.
size_t beep(lua_State* L,Graphics& g,const unsigned char* s,size_t i,size_t size) {
    auto& m=g.mem;
    auto status=[&](int id) { return m.audio ? m.audio->mixer.status(id) : -1; };
    int slot=-1;
    if (m.audio) m.audio->lock();
    for (int candidate=60;candidate<64 && slot<0;++candidate) {
        bool busy=false;
        for (int c=46;c<50;++c) busy|=status(c)==candidate;
        if (!busy) slot=candidate;
    }
    if (m.audio) m.audio->unlock();
    if (slot<0) slot=60;
    auto digit=[&](size_t at) { return at<size && s[at]>='0' && s[at]<='9'; };
    const bool chosen=digit(i);
    if (chosen) {
        slot=s[i++]-'0';
        if (digit(i)) slot=slot*10+s[i++]-'0';
        slot=std::min(slot,63);
    }
    const int address=0x3200+slot*68;
    uint8_t data[68]{};
    int speed=4, instrument=5, volume=5, effect=0, octave=3, count=0;
    auto next=[&]() { return ++i<size ? parameter(s[i]) : 0; };
    const size_t begin=i;
    for (;i<size;++i) {
        if (s[i]=='s') speed=next();
        else if (s[i]=='l') { data[66]=next(); data[67]=next(); }
        else break;
    }
    for (;i<size && count<32;++i) {
        constexpr int keys[]={9,11,0,2,4,5,7};
        if (s[i]=='i') instrument=next()&15;
        else if (s[i]=='v') volume=next()&7;
        else if (s[i]=='x') effect=next()&7;
        else if (s[i]=='.') ++count;
        else if (s[i]>='a' && s[i]<='g') {
            int key=keys[s[i]-'a'];
            if (i+1<size && (s[i+1]=='#' || s[i+1]=='-')) key+=s[++i]=='#' ? 1 : -1;
            if (digit(i+1)) octave=s[++i]-'0';
            key=std::clamp(key+octave*12,0,63);
            data[count*2]=key|((instrument&3)<<6);
            data[count*2+1]=((instrument>>2)&1)|(volume<<1)|(effect<<4)|((instrument&8)<<4);
            ++count;
        } else break;
    }
    i=std::min(i,size);
    if (i==begin && !chosen) {
        data[0]=46;
        data[1]=5<<1;
        speed=16;
    }
    if (i!=begin || !chosen) {
        data[65]=speed;
        for (int n=0;n<68;++n) m.write(address+n,data[n]);
    }
    lua_pushvalue(L,lua_upvalueindex(3));
    lua_pushinteger(L,slot);
    lua_call(L,1,0);
    return i;
}

int resume(lua_State* L);

// The string is at index 1. A delayed print keeps its Printer at index 2.
int run(lua_State* L,Printer p) {
    auto& t=text(L);
    auto& g=t.graphics;
    auto& m=g.mem;
    size_t size;
    auto s=reinterpret_cast<const unsigned char*>(lua_tolstring(L,1,&size));
    auto next=[&]() { return p.next<size ? parameter(s[p.next++]) : 0; };
    auto hex=[&](int digits) {
        int n=0;
        while (digits--) n=n*16+(next()&15);
        return n;
    };
    while (true) {
        if (p.wait>0) {
            --p.wait;
            lua_settop(L,1);
            new (lua_newuserdata(L,sizeof p)) Printer(p);
            lua_pushvalue(L,lua_upvalueindex(4));
            lua_callk(L,0,0,0,resume);
            continue;
        }
        if (p.next>=size) break;
        unsigned c=s[p.next++];
        const int repeat=p.repeat;
        p.repeat=1;
        if (c>=16) {
            for (int i=0;i<repeat;++i) p.character(g,c);
            p.wait=p.delay*repeat;
            continue;
        }
        const int step=std::max(p.line,p.height*(p.tall ? 2 : 1));
        if (c==0) { p.newline=false; break; }
        if (c==1) p.repeat=next();
        else if (c==2) { p.background=next(); p.solid=true; }
        else if (c==3) p.x+=next()-16;
        else if (c==4) p.y+=next()-16;
        else if (c==5) { p.x+=next()-16; p.y+=next()-16; }
        else if (c==7) p.next=beep(L,g,s,p.next,size);
        else if (c==8) p.x-=p.last;
        else if (c==9) {
            int origin=p.custom && (m.read(0x5605)&2) ? p.homeX : 0;
            if (p.tab>0) p.x+=p.tab-(((p.x-origin)%p.tab)+p.tab)%p.tab;
        }
        else if (c==10) { p.x=p.homeX; p.y+=step*repeat; p.line=0; }
        else if (c==11) {
            int offset=next();
            p.decorX=p.x; p.decorY=p.y;
            p.decorating=true;
            p.x+=offset%4-2-p.last;
            p.y+=offset/4-8;
        }
        else if (c==12) m.write(0x5f25,next());
        else if (c==13) p.x=p.homeX;
        else if (c==14) p.font(m,true);
        else if (c==15) p.font(m,false);
        else if (c==6 && p.next<size) {
            unsigned char command=s[p.next++];
            const bool on=command!='-';
            if (!on) {
                if (p.next>=size) break;
                command=s[p.next++];
            }
            switch (command) {
            case '1': case '2': case '3': case '4': case '5': case '6': case '7': case '8': case '9':
                p.wait=1<<(command-'1');
                break;
            case 'c': g.cls(next()); p.x=p.y=p.homeX=p.homeY=p.line=0; break;
            case 'd': p.delay=on ? next() : 0; break;
            case 'g': p.x=p.homeX; p.y=p.homeY; break;
            case 'h': p.homeX=p.x; p.homeY=p.y; break;
            case 'j': p.x=next()*4; p.y=next()*4; break;
            case 'r': p.wrap=on ? next()*4 : 0; break;
            case 's': p.tab=next(); break;
            case 'u': p.underline=on; break;
            case 'x': p.width=next(); p.wideWidth=p.width+(p.custom ? 0 : 4); break;
            case 'y': p.height=next(); break;
            case 'w': p.wide=on; break;
            case 't': p.tall=on; break;
            case '=': p.stripey=on; break;
            case 'p': p.wide=p.tall=p.stripey=on; break;
            case 'i': p.invert=on; break;
            case 'b': p.padding=on; break;
            case '#': p.solid=on; break;
            case 'o':
                if (!on) { p.outline=0; break; }
                if (p.next<size) {
                    unsigned char color=s[p.next++];
                    p.hollow=color=='!';
                    p.outlineColor=color=='!' || color=='$' ? g.pen() : parameter(color);
                    p.outline=hex(2);
                }
                break;
            case '@': case '!': {
                int address=hex(4);
                size_t n=command=='@' ? hex(4) : size;
                for (;n && p.next<size;--n) m.write(address++,s[p.next++]);
                break;
            }
            case '.': case ',': case ':': case ';': {
                uint64_t glyph=0;
                const bool digits=command==':' || command==';';
                for (int row=0;row<8 && p.next<size;++row)
                    glyph|=uint64_t(digits ? hex(2) : s[p.next++])<<(row*8);
                for (int i=0;i<repeat;++i) p.draw(g,glyph,8,8,command=='.' || command==':');
                p.wait=p.delay*repeat;
                break;
            }
            }
        }
    }
    if (p.newline) {
        p.x=p.homeX;
        p.y+=std::max(p.line,p.height*(p.tall ? 2 : 1));
    }
    t.margin=p.homeX;
    m.write(0x5f26,p.x);
    m.write(0x5f27,p.y);
    lua_pushinteger(L,p.right);
    return 1;
}
int resume(lua_State* L) {
    return run(L,*static_cast<Printer*>(lua_touserdata(L,2)));
}
int print(lua_State* L) {
    auto& t=text(L);
    auto& m=t.graphics.mem;
    Printer p;
    p.newline=p.scroll=lua_isnoneornil(L,3);
    p.x=p.newline ? m.read(0x5f26) : coord(L,2);
    p.y=p.newline ? m.read(0x5f27) : coord(L,3);
    int color=p.newline ? 2 : 4;
    if (!lua_isnoneornil(L,color)) m.write(0x5f25,coord(L,color));
    p.homeX=p.newline ? t.margin : p.x;
    p.homeY=p.y;
    p.right=p.x;
    p.defaults(m);
    lua_settop(L,1);
    lua_pushvalue(L,lua_upvalueindex(2));
    lua_insert(L,1);
    lua_call(L,1,1);
    luaL_checkstring(L,1);
    return run(L,p);
}
}

void Text::install(lua_State* L) {
    margin = 0;
    lua_pushlightuserdata(L,this);
    lua_pushcclosure(L,cursor,1);
    lua_setfield(L,-2,"cursor");
    lua_pushlightuserdata(L,this);
    // Keep the originals, in case the cart replaces these globals.
    lua_getfield(L,-2,"tostr");
    lua_getfield(L,-3,"sfx");
    lua_getfield(L,-4,"flip");
    lua_pushcclosure(L,print,4);
    lua_setfield(L,-2,"print");
}
}
