#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct lua_State;
namespace p8 {
class Memory;

// The 256 bytes a cart keeps under one cartdata() id.
struct Save {
    std::string id;
    bool existed=false;
    std::array<uint8_t,256> data{};
};

// Persistent cart data lives at 0x5e00 while its slot is open. Files are only
// written by flush(), so a replay cannot touch them until it is accepted.
class SaveData {
    std::vector<Save> session, disk;
    std::string current;
    bool opened=false;
    std::string filename(const std::string& id) const;
    Save read(const std::string& id) const;
    bool write(const Save&) const;
    void capture();
public:
    explicit SaveData(Memory& memory) : mem(memory) {}
    Memory& mem;
    // Without a directory, nothing is read or written.
    std::string directory;
    // Contents of each slot when this session first opened it. A restore
    // point needs them to repeat the session, even after the files change.
    std::vector<Save> initial, replay;

    void install(lua_State*);
    bool open(const std::string& id);
    // run() starts the cart again with the data it just wrote.
    void close();
    void clear();
    bool flush();
    // Hand a finished replay the real files.
    void attach(const std::string& path);
    // Everything except what is known about the files.
    void restore(const SaveData& saved);
};
}
