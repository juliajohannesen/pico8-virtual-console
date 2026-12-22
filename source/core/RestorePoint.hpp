#pragma once
#include "Machine.hpp"
#include <array>
#include <vector>

namespace p8 {
struct History {
    // One byte per simulated frame. Stop recording instead of truncating a save.
    static constexpr size_t limit=2*1024*1024;
    int seed=1;
    std::vector<uint8_t> masks;
    void record(unsigned mask) {
        if (masks.size()<limit) masks.push_back(mask&63);
        else seed=0;
    }
};

class RestorePoint {
    uint64_t cart=0, ram=0;
    int64_t created=0;
    History saved;
    std::vector<Save> saves;
    std::string path;
    bool valid=false;
    bool read(const std::string&);
    bool write(const std::string&) const;
public:
    std::array<uint8_t,8192> screen{};
    std::array<uint8_t,16> palette{};
    const std::string& filename() const { return path; }
    int64_t timestamp() const { return created; }
    bool available() const { return valid; }
    void open(const std::string& directory,uint64_t id);
    bool save(Machine&,const History&);
    // A cold load is built off-screen. The caller advances it in batches.
    const History& history() const { return saved; }
    // Cart data the candidate must start with to repeat the session.
    const std::vector<Save>& initialSaves() const { return saves; }
    bool matches(const Machine& candidate) const {
        return valid && candidate.cartridgeId()==cart && candidate.ramId()==ram;
    }
};
}
