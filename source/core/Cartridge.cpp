#include "Cartridge.hpp"
#include "Charset.hpp"
#include "modules/memory/Memory.hpp"
#include <cstdio>
#include <string_view>
#include <cctype>

namespace p8 {
namespace {
bool readFile(const std::string& path,std::string& text,std::string& error) {
    FILE* file=std::fopen(path.c_str(),"rb");
    if (!file) { error="Cannot open "+path; return false; }
    text.clear();
    char buffer[4096];
    while (size_t n=std::fread(buffer,1,sizeof buffer,file)) text.append(buffer,n);
    bool ok=!std::ferror(file);
    std::fclose(file);
    if (!ok) error="Cannot read "+path;
    return ok;
}
int digit(char c) { return c<='9' ? c-'0' : (c|32)-'a'+10; }
int byte(std::string_view row,int i) { return digit(row[i])*16+digit(row[i+1]); }
struct Section {
    std::string_view name;
    int width, rows, base;
};
constexpr Section sections[] = {
    {"lua",0,0,0},{"label",0,0,0},{"gfx",128,128,0},{"map",256,32,0x2000},
    {"gff",256,2,0x3000},{"music",11,64,0x3100},{"sfx",168,64,0x3200}
};

bool decode(const Section& s, int row, std::string_view line, uint8_t* rom) {
    if (row>=s.rows || line.size()!=unsigned(s.width)) return false;
    for (int i=0;i<s.width;++i) {
        if (s.name=="music" && i==2) { if (line[i]!=' ') return false; }
        else if (!std::isxdigit(static_cast<unsigned char>(line[i]))) return false;
    }
    if (s.name=="music") {
        int flags=byte(line,0);
        for (int i=0;i<4;++i)
            rom[s.base+row*4+i]=(byte(line,3+i*2)&127)|(((flags>>i)&1)<<7);
    } else if (s.name=="sfx") {
        auto dst=rom+s.base+row*68;
        for (int i=0;i<4;++i) dst[64+i]=byte(line,i*2);
        for (int i=0;i<32;++i) {
            int j=8+i*5, wave=digit(line[j+2]);
            dst[i*2]=(byte(line,j)&63)|((wave&3)<<6);
            dst[i*2+1]=((wave>>2)&1)|((digit(line[j+3])&7)<<1)|
                        ((digit(line[j+4])&7)<<4)|((wave&8)<<4);
        }
    } else {
        auto dst=rom+s.base+row*s.width/2;
        for (int i=0;i<s.width;i+=2) {
            int v=byte(line,i);
            dst[i/2]=s.name=="gfx" ? (v>>4)|(v<<4) : v;
        }
    }
    return true;
}
}

bool Cartridge::load(const std::string& path,const std::string& original,Memory& m,std::string& error) {
    std::string text;
    if (!readFile(path,text,error)) return false;
    name=path.substr(path.find_last_of("/\\")+1);
    if (!original.empty()) {
        if (!readFile(original,source,error)) return false;
        size_t split=source.find('\n');
        if (split==std::string::npos) { error="Invalid source map"; return false; }
        name=source.substr(0,split);
        source.erase(0,split+1);
    } else source=text;
    m.rom.fill(0);
    for (int i=0;i<256;++i) m.rom[0x3100+i]=0x41+(i&3);
    code.clear();
    const Section* section=nullptr;
    unsigned seen=0;
    int row=0, number=0;
    std::string_view rest(text);
    while (!rest.empty()) {
        ++number;
        size_t eol=rest.find('\n');
        auto line=rest.substr(0,eol);
        rest.remove_prefix(eol==rest.npos ? rest.size() : eol+1);
        if (!line.empty() && line.back()=='\r') line.remove_suffix(1);
        if (line.size()>4 && line.substr(0,2)=="__" && line.substr(line.size()-2)=="__" &&
            line.find_first_not_of("_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789")==line.npos) {
            auto tag=line.substr(2,line.size()-4);
            section=nullptr;
            for (auto& s: sections) if (s.name==tag) section=&s;
            if (!section) { error="Unsupported cart section: "+std::string(tag); return false; }
            unsigned flag=1u<<(section-sections);
            if (seen&flag) { error="Duplicate cart section: "+std::string(tag); return false; }
            seen|=flag;
            row=0;
        } else if (section==sections) appendP8scii(code,line);
        else if (section && section->width && !line.empty() && !decode(*section,row++,line,m.rom.data())) {
            error="Invalid "+std::string(section->name)+" row at line "+std::to_string(number);
            return false;
        }
        code+='\n'; // Preserve original line numbers through section removal.
    }
    if (code.find_first_not_of(" \r\t\n")==code.npos) { error="Missing __lua__ code"; return false; }
    return true;
}
}
