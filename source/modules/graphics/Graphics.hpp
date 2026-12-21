#pragma once
#include "modules/memory/Memory.hpp"

struct lua_State;
namespace p8 {
class Graphics {
public:
    explicit Graphics(Memory& memory) : mem(memory) {}
    Memory& mem;
    uint8_t secondary[16]{};
    bool connected = false;
    int lastX = 0, lastY = 0;

    void reset();
    void pal(int which);
    int pen() const { return mem.read(0x5f25); }
    void clip(int x, int y, int right, int bottom, bool intersect);
    void cls(int color);
    void textPixel(int x,int y);
    int get(int x,int y,bool sprite);
    void set(int x,int y,int color,bool sprite);
    void line(int x,int y,int x1,int y1,int color);
    void rect(int x,int y,int x1,int y1,int color,bool fill);
    void rectfill(int x,int y,int x1,int y1,int color) { rect(x,y,x1,y1,color,true); }
    void rounded(int x,int y,int w,int h,int r,int color,bool fill);
    void ellipse(int x,int y,int x1,int y1,int color,bool fill);
    void sprite(int sx,int sy,int sw,int sh,int x,int y,int w,int h,bool fx,bool fy);
    void map(int tx,int ty,int x,int y,int w,int h,int layers);
};
void installGraphics(lua_State*,Graphics&);
}
