#include "RestorePoint.hpp"
#include <cstdio>
#include <ctime>
#include <sys/stat.h>
#include <algorithm>

namespace p8 {
namespace {
// Only fixed-width values and bytes go to disk, never a Lua heap or pointers.
struct File {
    std::FILE* fp;
    uint32_t check=2166136261u;
    void checksum(const void* p,size_t n) {
        auto bytes=static_cast<const uint8_t*>(p);
        for (size_t i=0;i<n;++i) check=(check^bytes[i])*16777619u;
    }
    bool get(void* p,size_t n) {
        if (n && std::fread(p,1,n,fp)!=n) return false;
        checksum(p,n);
        return true;
    }
    bool put(const void* p,size_t n) {
        if (n && std::fwrite(p,1,n,fp)!=n) return false;
        checksum(p,n);
        return true;
    }
};
constexpr uint32_t legacy=0x01385650, unsaved=0x02385650, version=0x03385650;
}

bool RestorePoint::read(const std::string& name) {
    File f{std::fopen(name.c_str(),"rb")};
    if (!f.fp) return false;
    uint32_t header[3],check;
    uint64_t id;
    bool ok=f.get(header,sizeof header) && (header[0]==version || header[0]==unsaved || header[0]==legacy) &&
        header[1]>0 && header[1]<=0x7fffffff && header[2]<=History::limit &&
        f.get(&id,sizeof id) && id==cart &&
        f.get(&ram,sizeof ram) && (header[0]==legacy || f.get(&created,sizeof created)) &&
        f.get(screen.data(),screen.size()) &&
        f.get(palette.data(),palette.size());
    saves.clear();
    uint32_t count=0;
    if (ok && header[0]==version) ok=f.get(&count,sizeof count) && count<=64;
    while (ok && count--) {
        Save save;
        uint8_t info[2];
        ok=f.get(info,sizeof info) && info[0]<=64;
        if (!ok) break;
        save.id.resize(info[0]);
        save.existed=info[1];
        ok=f.get(&save.id[0],save.id.size()) && f.get(save.data.data(),save.data.size());
        saves.push_back(std::move(save));
    }
    if (ok) {
        saved.seed=header[1];
        saved.masks.resize(header[2]);
        ok=f.get(saved.masks.data(),saved.masks.size()) &&
            std::fread(&check,sizeof check,1,f.fp)==1 && check==f.check &&
            std::fgetc(f.fp)==EOF && !std::ferror(f.fp) &&
            std::all_of(saved.masks.begin(),saved.masks.end(),[](uint8_t mask){return mask<64;});
    }
    if (ok && header[0]==legacy) {
        struct stat info{};
        created=stat(name.c_str(),&info)==0 ? info.st_mtime : 0;
    }
    std::fclose(f.fp);
    return ok;
}

bool RestorePoint::write(const std::string& name) const {
    File f{std::fopen(name.c_str(),"wb")};
    if (!f.fp) return false;
    uint32_t header[]={version,uint32_t(saved.seed),uint32_t(saved.masks.size())};
    bool ok=f.put(header,sizeof header) && f.put(&cart,sizeof cart) && f.put(&ram,sizeof ram)
        && f.put(&created,sizeof created)
        && f.put(screen.data(),screen.size()) && f.put(palette.data(),palette.size());
    uint32_t count=saves.size();
    ok=ok && f.put(&count,sizeof count);
    for (auto& save : saves) {
        uint8_t info[]={uint8_t(save.id.size()),save.existed};
        ok=ok && f.put(info,sizeof info) && f.put(save.id.data(),save.id.size())
            && f.put(save.data.data(),save.data.size());
    }
    ok=ok && f.put(saved.masks.data(),saved.masks.size()) && std::fwrite(&f.check,sizeof f.check,1,f.fp)==1;
    return std::fclose(f.fp)==0 && ok;
}

void RestorePoint::open(const std::string& directory,uint64_t id) {
    cart=id;
    char filename[32];
    std::snprintf(filename,sizeof filename,"/%08x%08x.p8r",unsigned(id>>32),unsigned(id));
    path=directory+filename;
    valid=read(path);
    if (valid) {
        // A previous write may have finished just before power was lost.
        std::remove((path+".bak").c_str());
    } else if (read(path+".bak")) {
        valid=true;
        std::remove(path.c_str());
        std::rename((path+".bak").c_str(),path.c_str());
    }
}

bool RestorePoint::save(Machine& machine,const History& history) {
    if (history.seed<=0 || history.masks.size()>History::limit || machine.cartridgeId()!=cart ||
        machine.saves.initial.size()>64)
        return false;
    auto next=std::make_unique<RestorePoint>();
    next->cart=cart;
    next->created=std::time(nullptr);
    next->path=path;
    next->ram=machine.ramId();
    next->saved=history;
    next->saves=machine.saves.initial;
    std::copy_n(machine.screen(),screen.size(),next->screen.begin());
    for (int i=0;i<16;++i) next->palette[i]=machine.peek(0x5f10+i);
    auto temp=path+".tmp", backup=path+".bak";
    if (!next->write(temp)) return false;
    // FAT cannot rename over an existing file. Keep the old slot recoverable
    // until the new file is fully closed and installed.
    if (valid) {
        if (std::rename(path.c_str(),backup.c_str())) return false;
    } else std::remove(path.c_str());
    if (std::rename(temp.c_str(),path.c_str())) {
        if (valid) std::rename(backup.c_str(),path.c_str());
        return false;
    }
    std::remove(backup.c_str());
    next->valid=true;
    *this=std::move(*next);
    if (!machine.checkpoint()) machine.forget();
    return true;
}
}
