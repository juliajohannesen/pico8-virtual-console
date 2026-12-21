#pragma once
#include <string>
namespace p8 {
class Memory;
struct Cartridge {
    std::string name, source, code;
    bool load(const std::string& path,const std::string& original,Memory&,std::string& error);
};
}
