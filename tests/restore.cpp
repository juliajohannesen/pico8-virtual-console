#include "core/RestorePoint.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

// Saved data must persist, survive run(), and roll back with restore points.
static void testSaves(const std::filesystem::path& dir) {
    namespace fs=std::filesystem;
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto cart=(dir/"save.p8").string();
    std::ofstream(cart) << R"(__lua__
found=cartdata("p8vc_Test/1")
assert(cartdata("p8vc_Test/1")==found and not cartdata("other"))
poke(0x4300,found and 1 or 0,stat(6)=="again" and 1 or 0)
function _update()
 if btnp(4) then dset(0,dget(0)+1.5) end
 if btnp(5) then run("again") end
 poke4(0x4304,dget(0))
 dset(64,9) dset(-1,9)
 assert(dget(64)==0)
end
)";
    auto name=(dir/"p8vc_%54est%2f1.p8d").string();
    auto start=[&](bool disk=true) {
        auto m=std::make_unique<p8::Machine>();
        if (disk) m->saves.directory=dir.string();
        return m;
    };
    auto boot=[&](p8::Machine& m) {
        if (!m.load("runtime",cart,"",5)) { std::cerr<<m.error; std::abort(); }
    };
    auto value=[](p8::Machine& m) { return m.peek(0x4306)+m.peek(0x4305)/256.; };
    p8::History history;
    auto step=[&](p8::Machine& m,unsigned mask) {
        history.record(mask);
        if (!m.step(mask)) { std::cerr<<m.error; std::abort(); }
    };
    auto m=start();
    boot(*m);
    assert(m->peek(0x4300)==0);
    step(*m,0);
    assert(m->saves.flush() && !fs::exists(name)); // Nothing worth a file yet.
    step(*m,16);
    assert(m->saves.flush() && fs::exists(name) && value(*m)==1.5);
    // run() keeps the data in memory, before and after it reaches the disk.
    step(*m,0); step(*m,16); step(*m,32); step(*m,0); step(*m,0);
    assert(m->peek(0x4300)==1 && m->peek(0x4301)==1 && value(*m)==3);
    assert(m->saves.flush());

    // A session that starts with 3 saves a restore point at 4.5, then goes on.
    m=start();
    boot(*m);
    history={};
    history.seed=5;
    assert(m->peek(0x4300)==1);
    step(*m,16);
    p8::RestorePoint point;
    point.open(dir.string(),m->cartridgeId());
    assert(point.save(*m,history));
    step(*m,0); step(*m,16);
    assert(value(*m)==6 && m->saves.flush());
    assert(m->rewind());
    assert(m->saves.flush());
    step(*m,0);
    assert(value(*m)==4.5);
    step(*m,16);
    assert(value(*m)==6 && m->saves.flush());

    // Replaying must begin from 3 and leave the file alone until accepted.
    p8::RestorePoint disk;
    disk.open(dir.string(),m->cartridgeId());
    assert(disk.available() && disk.initialSaves().size()==1);
    auto replay=start(false);
    replay->saves.replay=disk.initialSaves();
    boot(*replay);
    for (auto mask : disk.history().masks) assert(replay->step(mask));
    assert(disk.matches(*replay) && replay->saves.flush());
    auto stored=[&]() {
        auto fresh=start();
        boot(*fresh);
        assert(fresh->step(0));
        return value(*fresh);
    };
    assert(stored()==6);
    replay->saves.attach(dir.string());
    assert(replay->saves.flush() && stored()==4.5);

    // An interrupted replacement falls back to the previous file.
    fs::rename(name,name+".bak");
    assert(stored()==4.5 && fs::exists(name) && !fs::exists(name+".bak"));
    std::ofstream(name,std::ios::binary|std::ios::app).put('x');
    assert(stored()==0);
    fs::remove_all(dir);
}

static void testCommands(const std::filesystem::path& dir) {
    auto cart=(dir/"commands.p8").string();
    std::ofstream(cart) << R"(__lua__
poke(0x4300,7)
function _update()
 if btnp(4) then extcmd("pause") end
 if btnp(5) then extcmd("shutdown") end
 if btnp(0) then poke(0x4300,1) extcmd("reset") assert(false) end
end
)";
    p8::Machine m;
    assert(m.load("runtime",cart,"",5));
    assert(m.step(0) && !m.pauseRequested && !m.exitRequested);
    assert(m.step(16) && m.pauseRequested && !m.exitRequested);
    assert(m.step(32) && !m.pauseRequested && m.exitRequested);
    assert(m.step(1) && !m.exitRequested && m.peek(0x4300)==1);
    assert(m.step(0) && m.peek(0x4300)==7);
    std::filesystem::remove(cart);
}

int main(int argc,char** argv) {
    assert(argc>=3);
    namespace fs=std::filesystem;
    auto dir=fs::path(argv[1]);
    fs::create_directories(dir);
    testSaves(dir/"saves");
    testCommands(dir);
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
            constexpr int saves=28+8192+16; // The original had no cart data.
            legacy.erase(legacy.begin()+saves,legacy.begin()+saves+4);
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
