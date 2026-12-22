#include "Graphics.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace p8 {
namespace {
using std::min;
using std::max;
int pixel(const uint8_t* data,int x,int y) {
    return (data[y*64+x/2] >> ((x&1)*4))&15;
}
void put(uint8_t* data,int x,int y,int c) {
    auto& byte = data[y*64+x/2];
    int shift = (x&1)*4;
    byte = (byte & ~(15<<shift)) | ((c&15)<<shift);
}
bool inside(int x,int y) { return unsigned(x)<128 && unsigned(y)<128; }

// Read the mapped windows and registers once per API call. Direct pokes
// take effect immediately, without duplicating state in the Lua bindings.
struct Raster {
    const uint8_t *src, *secondary;
    uint8_t* dst;
    int l,t,r,b,cx,cy,pattern,flags,outside;
    uint8_t palette[16];
    // Inverted shapes collect their rows here, then fill everything else.
    // All fillable shapes are convex, so one run per row describes them.
    struct Rows { int start[128],end[128]; };
    std::unique_ptr<Rows> rows;
    void invert() {
        rows=std::make_unique<Rows>();
        std::fill_n(rows->start,128,128);
        std::fill_n(rows->end,128,-1);
    }
    void finish(int c) {
        if (!rows) return;
        auto shape=std::move(rows);
        for (int y=t;y<b;++y) {
            if (shape->end[y]<0) { span(l,r-1,y,c); continue; }
            span(l,shape->start[y]-1,y,c);
            span(shape->end[y]+1,r-1,y,c);
        }
    }

    explicit Raster(Graphics& g) {
        auto& m = g.mem;
        src=m.gfx(); dst=m.screen(); secondary=g.secondary;
        l=m.read(0x5f20); t=m.read(0x5f21);
        r=min(128,int(m.read(0x5f22))); b=min(128,int(m.read(0x5f23)));
        cx=m.read16(0x5f28); cy=m.read16(0x5f2a);
        pattern=m.read16(0x5f31); flags=m.read(0x5f33);
        outside=(m.read(0x5f36)&16) ? m.read(0x5f59) : 0;
        for (int i=0;i<16;++i) palette[i]=m.read(0x5f00+i);
    }
    int ink(int color) const {
        int low=palette[color&15]&15;
        if (flags&1) return secondary[low];
        return low | ((palette[(color>>4)&15]&15)<<4);
    }
    void dot(int x,int y,int c) const {
        if (x<l || x>=r || y<t || y>=b) return;
        if (rows) { span(x,x,y,c); return; }
        if (pattern & (0x8000 >> ((y&3)*4+(x&3)))) {
            if (flags>=4) return;
            c >>= 4;
        }
        put(dst,x,y,c);
    }
    void span(int x,int end,int y,int c) const {
        if (y<t || y>=b) return;
        x=max(x,l); end=min(end,r-1);
        if (x>end) return;
        if (rows) {
            rows->start[y]=min(rows->start[y],x);
            rows->end[y]=max(rows->end[y],end);
            return;
        }
        if (pattern) {
            for (;x<=end;++x) dot(x,y,c);
            return;
        }
        if (x&1) put(dst,x++,y,c);
        if (!(end&1)) put(dst,end--,y,c);
        if (x<=end) std::memset(dst+y*64+x/2,(c&15)*17,(end-x+1)/2);
    }
    void sprite(int sx,int sy,int sw,int sh,int x,int y,int w,int h,bool fx=false,bool fy=false) const {
        x-=cx; y-=cy;
        if (w<0) { x+=w; w=-w; fx=!fx; }
        if (h<0) { y+=h; h=-h; fy=!fy; }
        if (!w || !h || sw<=0 || sh<=0) return;
        // Tilemaps and 1:1 sprites avoid divisions and out-of-range tests.
        if (!fx && !fy && w==sw && h==sh && !(flags&2) &&
            sx>=0 && sy>=0 && sx+w<=128 && sy+h<=128) {
            const int start=max(0,l-x), end=min(w,r-x);
            // Whole map tiles normally line up with byte boundaries. Read each
            // pair once and preserve the destination under transparent pixels.
            // Keep ordered single-pixel writes when windows alias.
            if (src!=dst && !((sx|x|start|end)&1) && start<end) {
                for (int j=max(0,t-y);j<min(h,b-y);++j) {
                    auto from=src+(sy+j)*64+(sx+start)/2;
                    auto to=dst+(y+j)*64+(x+start)/2;
                    for (int i=start;i<end;i+=2,++to) {
                        unsigned pair=*from++;
                        int a=palette[pair&15], b=palette[pair>>4];
                        if (a<16 || b<16)
                            *to=(a<16 ? a : *to&15) | (b<16 ? b<<4 : *to&240);
                    }
                }
                return;
            }
            for (int j=max(0,t-y);j<min(h,b-y);++j)
                for (int i=start;i<end;++i) {
                    int c=palette[pixel(src,sx+i,sy+j)];
                    if (c<16) put(dst,x+i,y+j,c);
                }
            return;
        }
        for (int j=max(0,t-y);j<min(h,b-y);++j) {
            int v=int(int64_t(j)*sh/h);
            v=sy+(fy ? sh-1-v : v);
            for (int i=max(0,l-x);i<min(w,r-x);++i) {
                int u=int(int64_t(i)*sw/w);
                u=sx+(fx ? sw-1-u : u);
                int c=palette[inside(u,v) ? pixel(src,u,v) : outside&15];
                if (c>=16) continue;
                if (flags&2) dot(x+i,y+j,secondary[c]);
                else put(dst,x+i,y+j,c);
            }
        }
    }
};
}

void Graphics::reset() {
    connected=false;
    textureBits=13;
    pal(-1);
}
void Graphics::pal(int which) {
    for (int i=0;i<16;++i) {
        if (which==-1 || which==0) mem.write(0x5f00+i,i ? i : 16);
        if (which==-1 || which==1) mem.write(0x5f10+i,i);
        if (which==-1 || which==2) secondary[i]=17*i;
    }
}
void Graphics::clip(int x,int y,int right,int bottom,bool intersect) {
    int edges[]={x,y,right,bottom};
    for (int i=0;i<4;++i) {
        int v=std::clamp(edges[i],0,128);
        int old=mem.read(0x5f20+i);
        if (intersect) v=i<2 ? max(v,old) : min(v,old);
        if (i>=2) v=max(v,int(mem.read(0x5f20+i-2)));
        mem.write(0x5f20+i,v);
    }
}
void Graphics::cls(int color) {
    clip(0,0,128,128,false);
    mem.write16(0x5f26,0);
    std::memset(mem.screen(),(mem.read(0x5f00+(color&15))&15)*17,8192);
}
void Graphics::textPixel(int x,int y,int color) {
    x-=mem.read16(0x5f28); y-=mem.read16(0x5f2a);
    if (inside(x,y) && x>=mem.read(0x5f20) && y>=mem.read(0x5f21) &&
        x<mem.read(0x5f22) && y<mem.read(0x5f23))
        put(mem.screen(),x,y,mem.read(0x5f00+(color&15)));
}
int Graphics::get(int x,int y,bool sprite) {
    if (!sprite) { x-=mem.read16(0x5f28); y-=mem.read16(0x5f2a); }
    if (!inside(x,y)) return (mem.read(0x5f36)&16) ? mem.read(sprite ? 0x5f59 : 0x5f5b) : 0;
    return pixel(sprite ? mem.gfx() : mem.screen(),x,y);
}
void Graphics::set(int x,int y,int color,bool sprite) {
    if (sprite) { if (inside(x,y)) put(mem.gfx(),x,y,color); return; }
    Raster s(*this);
    s.dot(x-s.cx,y-s.cy,s.ink(color));
}
void Graphics::line(int x,int y,int x1,int y1,int color) {
    Raster s(*this);
    x-=s.cx; y-=s.cy; x1-=s.cx; y1-=s.cy;
    int c=s.ink(color);
    if (y==y1) { s.span(min(x,x1),max(x,x1),y,c); return; }
    bool steep=std::abs(y1-y)>std::abs(x1-x);
    if (steep) { std::swap(x,y); std::swap(x1,y1); }
    if (x>x1) { std::swap(x,x1); std::swap(y,y1); }
    for (int i=max(0,x);i<=min(127,x1);++i) {
        int j=y+int(std::floor(double(i-x)*(y1-y)/(x1-x)+0.5));
        if (steep) s.dot(j,i,c); else s.dot(i,j,c);
    }
}
static bool inverted(const Memory& m,int color,bool fill) {
    return fill && (color&0x1800)==0x1800 && (m.read(0x5f34)&2);
}
void Graphics::rect(int x,int y,int x1,int y1,int color,bool fill) {
    Raster s(*this);
    if (x>x1) std::swap(x,x1);
    if (y>y1) std::swap(y,y1);
    x-=s.cx; y-=s.cy; x1-=s.cx; y1-=s.cy;
    int c=s.ink(color);
    if (inverted(mem,color,fill)) s.invert();
    else if (fill && !s.pattern && x<=0 && x1>=127 && y<=0 && y1>=127 &&
        !s.l && !s.t && s.r==128 && s.b==128) {
        std::memset(s.dst,(c&15)*17,8192);
        return;
    }
    for (int j=max(s.t,y);j<=min(s.b-1,y1);++j) {
        if (fill || j==y || j==y1) s.span(x,x1,j,c);
        else { s.dot(x,j,c); s.dot(x1,j,c); }
    }
    s.finish(c);
}
void Graphics::rounded(int x,int y,int w,int h,int radius,int color,bool fill) {
    if (w<=0 || h<=0) return;
    Raster s(*this);
    x-=s.cx; y-=s.cy;
    int right=x+w-1,bottom=y+h-1,c=s.ink(color);
    int r=std::clamp(radius,0,min(w,h)/2);
    if (inverted(mem,color,fill)) s.invert();
    auto inset=[&](int dist) {
        int d=max(0,r-dist);
        return min((w-1)/2,r-int(std::sqrt(double(r)*r-double(d)*d)));
    };
    for (int j=max(s.t,y);j<=min(s.b-1,bottom);++j) {
        int edge=min(j-y,bottom-j),i=inset(edge);
        if (fill || !edge) s.span(x+i,right-i,j,c);
        else {
            int k=max(i,inset(edge-1)-1);
            s.span(x+i,x+k,j,c);
            s.span(right-k,right-i,j,c);
        }
    }
    s.finish(c);
}
void Graphics::ellipse(int x,int y,int x1,int y1,int color,bool fill) {
    Raster s(*this);
    if (x>x1) std::swap(x,x1);
    if (y>y1) std::swap(y,y1);
    x-=s.cx; y-=s.cy; x1-=s.cx; y1-=s.cy;
    int c=s.ink(color);
    double mx=(x+x1)/2., my=(y+y1)/2., rx=(x1-x)/2., ry=(y1-y)/2.;
    if (inverted(mem,color,fill)) s.invert();
    if (!ry) { s.span(x,x1,y,c); s.finish(c); return; }
    auto arc=[](double mid,double radius,double u) {
        return int(std::floor(mid+radius*std::sqrt(max(0.,1-u*u))+.5));
    };
    for (int j=max(s.t,y);j<=min(s.b-1,y1);++j) {
        int end=arc(mx,rx,(j-my)/ry),start=x+x1-end;
        if (fill) s.span(start,end,j,c);
        else { s.dot(start,j,c); s.dot(end,j,c); }
    }
    if (!rx) { s.finish(c); return; }
    for (int i=max(s.l,x);i<=min(s.r-1,x1);++i) {
        int end=arc(my,ry,(i-mx)/rx);
        s.dot(i,y+y1-end,c);
        s.dot(i,end,c);
    }
    s.finish(c);
}
void Graphics::sprite(int sx,int sy,int sw,int sh,int x,int y,int w,int h,bool fx,bool fy) {
    Raster(*this).sprite(sx,sy,sw,sh,x,y,w,h,fx,fy);
}
void Graphics::tline(int x,int y,int x1,int y1,int32_t u,int32_t v,int32_t du,int32_t dv,int layers) {
    Raster s(*this);
    x-=s.cx; y-=s.cy; x1-=s.cx; y1-=s.cy;
    const bool zero=mem.read(0x5f36)&8;
    // Loop within a power of two number of tiles, or all 256.
    auto wrap=[&](int reg) {
        unsigned tiles=mem.read(reg);
        return uint32_t((uint64_t(tiles ? tiles : 256)*8<<textureBits)-1);
    };
    const uint32_t maskU=wrap(0x5f38), maskV=wrap(0x5f39);
    const int offsetU=mem.read(0x5f3a), offsetV=mem.read(0x5f3b);
    const bool steep=std::abs(y1-y)>std::abs(x1-x);
    if (steep) { std::swap(x,y); std::swap(x1,y1); }
    const int step=x<=x1 ? 1 : -1;
    // Measure from the left end so both directions cover the same pixels as line().
    const int from=step>0 ? x : x1, base=step>0 ? y : y1, rise=step>0 ? y1-y : y-y1;
    const int length=std::abs(x1-x);
    const int first=max(0,step>0 ? -x : x-127), last=min(length,step>0 ? 127-x : x);
    uint32_t tu=uint32_t(u)+uint32_t(du)*uint32_t(first), tv=uint32_t(v)+uint32_t(dv)*uint32_t(first);
    for (int n=first;n<=last;++n,tu+=du,tv+=dv) {
        int i=x+n*step;
        int j=length ? base+int(std::floor(double(i-from)*rise/length+.5)) : y;
        int px=steep ? j : i, py=steep ? i : j;
        if (px<s.l || px>=s.r || py<s.t || py>=s.b) continue;
        int pu=(tu&maskU)>>textureBits, pv=(tv&maskV)>>textureBits;
        int tile=mem.mget(((pu>>3)+offsetU)&255,((pv>>3)+offsetV)&255);
        if ((!tile && !zero) || (layers && !(mem.read(0x3000+tile)&layers))) continue;
        int c=s.palette[pixel(s.src,tile%16*8+(pu&7),tile/16*8+(pv&7))];
        if (c>=16) continue;
        if (s.flags&2) s.dot(px,py,s.secondary[c]);
        else put(s.dst,px,py,c);
    }
}
void Graphics::map(int tx,int ty,int x,int y,int w,int h,int layers) {
    Raster s(*this);
    bool zero=mem.read(0x5f36)&8;
    int ox=x-s.cx,oy=y-s.cy;
    int left=max({0,-tx,(s.l-ox)>>3}), top=max({0,-ty,(s.t-oy)>>3});
    int right=min({w,mem.mapWidth()-tx,((s.r-1-ox)>>3)+1});
    int bottom=min({h,mem.mapHeight()-ty,((s.b-1-oy)>>3)+1});
    for (int j=top;j<bottom;++j) for (int i=left;i<right;++i) {
        int n=mem.mget(tx+i,ty+j);
        if ((!n && !zero) || (layers && !(mem.read(0x3000+n)&layers))) continue;
        s.sprite(n%16*8,n/16*8,8,8,x+i*8,y+j*8,8,8);
    }
}
}
