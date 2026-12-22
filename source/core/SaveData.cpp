#include "SaveData.hpp"
#include "modules/memory/Memory.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <lua.h>
#include <lauxlib.h>

namespace p8 {
namespace {
constexpr int base=0x5e00;
constexpr size_t maxId=64;
constexpr uint8_t magic[]={'P','8','D',1};

Save* find(std::vector<Save>& saves,const std::string& id) {
    auto it=std::find_if(saves.begin(),saves.end(),[&](const Save& s){ return s.id==id; });
    return it==saves.end() ? nullptr : &*it;
}
uint32_t checksum(const Save& save) {
    uint32_t check=2166136261u;
    for (auto byte : save.data) check=(check^byte)*16777619u;
    return check;
}
bool load(const std::string& path,Save& save) {
    auto file=std::fopen(path.c_str(),"rb");
    if (!file) return false;
    uint8_t header[sizeof magic];
    uint32_t check;
    bool ok=std::fread(header,1,sizeof header,file)==sizeof header &&
        std::equal(header,header+sizeof header,magic) &&
        std::fread(save.data.data(),1,save.data.size(),file)==save.data.size() &&
        std::fread(&check,sizeof check,1,file)==1 && check==checksum(save) &&
        std::fgetc(file)==EOF;
    std::fclose(file);
    if (!ok) save.data.fill(0);
    return ok;
}
SaveData& saves(lua_State* L) {
    return *static_cast<SaveData*>(lua_touserdata(L,lua_upvalueindex(1)));
}
int cartdata(lua_State* L) {
    size_t size;
    auto id=luaL_checklstring(L,1,&size);
    if (!size || size>maxId) return luaL_error(L,"cartdata id must have 1 to 64 characters");
    lua_pushboolean(L,saves(L).open(std::string(id,size)));
    return 1;
}
// Slots 0..63, or -1.
int slot(lua_State* L) {
    double n=std::floor(double(luaL_checknumber(L,1)));
    return n>=0 && n<64 ? base+int(n)*4 : -1;
}
int dget(lua_State* L) {
    auto& m=saves(L).mem;
    int a=slot(L);
    lua_pushnumber(L,a<0 ? 0 : m.read16(a+2)+uint16_t(m.read16(a))/65536.0);
    return 1;
}
int dset(lua_State* L) {
    auto& m=saves(L).mem;
    int a=slot(L);
    double value=double(luaL_optnumber(L,2,0)), whole=std::floor(value);
    if (a<0) return 0;
    m.write16(a,int(std::floor((value-whole)*65536)));
    m.write16(a+2,int(whole));
    return 0;
}
}

std::string SaveData::filename(const std::string& id) const {
    // FAT ignores case and rejects some characters, so escape all but the
    // documented ones.
    std::string name=directory+"/";
    for (unsigned char c : id) {
        if ((c>='a' && c<='z') || (c>='0' && c<='9') || c=='_' || c=='-') name+=char(c);
        else {
            char hex[4];
            std::snprintf(hex,sizeof hex,"%%%02x",c);
            name+=hex;
        }
    }
    return name+".p8d";
}

Save SaveData::read(const std::string& id) const {
    Save save;
    save.id=id;
    if (directory.empty()) return save;
    auto path=filename(id);
    save.existed=load(path,save);
    if (!save.existed && load(path+".bak",save)) {
        // Power was lost while the file was being replaced.
        save.existed=true;
        std::remove(path.c_str());
        std::rename((path+".bak").c_str(),path.c_str());
    }
    return save;
}

bool SaveData::write(const Save& save) const {
    auto path=filename(save.id), temp=path+".tmp", backup=path+".bak";
    auto file=std::fopen(temp.c_str(),"wb");
    if (!file) return false;
    uint32_t check=checksum(save);
    bool ok=std::fwrite(magic,1,sizeof magic,file)==sizeof magic &&
        std::fwrite(save.data.data(),1,save.data.size(),file)==save.data.size() &&
        std::fwrite(&check,sizeof check,1,file)==1;
    if (std::fclose(file) || !ok) return false;
    // FAT cannot rename over an existing file. Keep one good copy throughout.
    std::remove(backup.c_str());
    bool replaced=!std::rename(path.c_str(),backup.c_str());
    if (std::rename(temp.c_str(),path.c_str())) {
        if (replaced) std::rename(backup.c_str(),path.c_str());
        return false;
    }
    std::remove(backup.c_str());
    return true;
}

void SaveData::capture() {
    if (!opened) return;
    auto& data=find(session,current)->data;
    for (int i=0;i<256;++i) data[i]=mem.read(base+i);
}

bool SaveData::open(const std::string& id) {
    // A cart may only use one slot per execution.
    if (opened) return id==current && find(session,id)->existed;
    auto save=find(session,id);
    if (!save) {
        Save first;
        first.id=id;
        if (auto pinned=find(replay,id)) first=*pinned;
        else {
            first=read(id);
            disk.push_back(first);
        }
        initial.push_back(first);
        session.push_back(first);
        save=&session.back();
    }
    opened=true;
    current=id;
    for (int i=0;i<256;++i) mem.write(base+i,save->data[i]);
    return save->existed;
}

void SaveData::close() {
    capture();
    if (opened) find(session,current)->existed=true;
    opened=false;
}

void SaveData::clear() {
    session.clear();
    disk.clear();
    initial.clear();
    opened=false;
}

bool SaveData::flush() {
    capture();
    if (directory.empty()) return true;
    bool ok=true;
    for (auto& save : session) {
        auto known=find(disk,save.id);
        if (known && known->data==save.data) continue;
        if (!write(save)) { ok=false; continue; }
        if (known) known->data=save.data;
        else disk.push_back(save);
    }
    return ok;
}

void SaveData::attach(const std::string& path) {
    directory=path;
    replay.clear();
    disk.clear();
    for (auto& save : session) disk.push_back(read(save.id));
}

void SaveData::restore(const SaveData& saved) {
    session=saved.session;
    initial=saved.initial;
    current=saved.current;
    opened=saved.opened;
}

void SaveData::install(lua_State* L) {
    static const luaL_Reg methods[]={{"cartdata",cartdata},{"dget",dget},{"dset",dset},{nullptr,nullptr}};
    lua_pushlightuserdata(L,this);
    luaL_setfuncs(L,methods,1);
}
}
