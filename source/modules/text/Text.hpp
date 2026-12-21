#pragma once
struct lua_State;
namespace p8 {
class Graphics;
struct Text {
    Graphics& graphics;
    int margin = 0;
    void install(lua_State*);
};
}
