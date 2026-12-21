#include "core/RestorePoint.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

int main(int argc,char** argv) {
    assert(argc>=3);
    namespace fs=std::filesystem;
    auto dir=fs::path(argv[1]);
    fs::create_directories(dir);
    for (int cart=2;cart<argc;++cart) {
        p8::History history;
        history.seed=581;
        auto audio=std::make_unique<p8::Audio>();
        auto live=std::make_unique<p8::Machine>(audio.get());
        assert(live->load("runtime",argv[cart],"",history.seed));
        assert(!live->rewind());
        p8::RestorePoint point;
        point.open(dir.string(),live->cartridgeId());
        auto step=[&](p8::Machine& m,unsigned mask){
            if (!m.step(mask)) { std::cerr<<m.error; std::abort(); }
        };
        for (int i=0;i<150;++i) {
            history.record(i==30 ? 16 : i>=120 ? 2 : 0);
            step(*live,history.masks.back());
        }
        assert(point.save(*live,history));
        auto origin=live->ramId();
        auto advance=[&]() {
            for (int i=0;i<200;++i) step(*live,i%15);
            return live->ramId();
        };
        auto expected=advance();
        std::array<int16_t,512> sound{},repeat{};
        audio->mixer.render(sound.data(),sound.size());
        for (int i=0;i<3;++i) {
            assert(live->rewind() && live->ramId()==origin);
            assert(advance()==expected);
            audio->mixer.render(repeat.data(),repeat.size());
            assert(sound==repeat);
        }
        assert(live->load("runtime",argv[cart],"",77));
        assert(live->rewind() && live->ramId()==origin);
        p8::RestorePoint disk;
        disk.open(dir.string(),live->cartridgeId());
        assert(disk.available());
        assert(disk.timestamp()>0 && disk.timestamp()==point.timestamp());
        // Recreate the original header and checksum without the timestamp.
        {
            std::ifstream stream(point.filename(),std::ios::binary);
            std::vector<uint8_t> legacy(std::istreambuf_iterator<char>(stream),{});
            stream.close();
            legacy[3]=1;
            legacy.erase(legacy.begin()+28,legacy.begin()+36);
            legacy.resize(legacy.size()-4);
            uint32_t check=2166136261u;
            for (auto byte : legacy) check=(check^byte)*16777619u;
            std::ofstream old(point.filename(),std::ios::binary);
            old.write(reinterpret_cast<const char*>(legacy.data()),legacy.size());
            old.write(reinterpret_cast<const char*>(&check),sizeof check);
        }
        disk.open(dir.string(),live->cartridgeId());
        assert(disk.matches(*live) && disk.timestamp()>0);
        auto fresh=std::make_unique<p8::Machine>();
        assert(fresh->load("runtime",argv[cart],"",disk.history().seed));
        for (auto mask : disk.history().masks) step(*fresh,mask);
        assert(disk.matches(*fresh));
        assert(std::equal(disk.screen.begin(),disk.screen.end(),fresh->screen()));
        for (int i=0;i<200;++i) step(*fresh,i%15);
        assert(fresh->ramId()==expected);
        assert(fresh->load("runtime",argv[cart],"",disk.history().seed));
        for (auto mask : disk.history().masks) step(*fresh,mask);
        assert(disk.matches(*fresh));
        step(*live,8);
        history.record(8);
        fs::create_directory(point.filename()+".tmp");
        assert(!point.save(*live,history));
        assert(point.matches(*fresh));
        fs::remove(point.filename()+".tmp");
        assert(point.save(*live,history));
        assert(!point.matches(*fresh));
        fs::path file=point.filename();
        fs::rename(file,file.string()+".bak");
        disk.open(dir.string(),live->cartridgeId());
        assert(disk.matches(*live));
        std::ofstream(file,std::ios::binary|std::ios::app).put('x');
        disk.open(dir.string(),live->cartridgeId());
        assert(!disk.available());
        fs::remove(file);
    }
}
