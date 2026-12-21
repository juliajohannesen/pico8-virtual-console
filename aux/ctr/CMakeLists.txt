cmake_minimum_required(VERSION 3.18)
project(p8vc LANGUAGES CXX)
set(Z8LUA_DIR "${CMAKE_CURRENT_LIST_DIR}/../../vendor/z8lua")
set(Z8LUA_SOURCES
    ${Z8LUA_DIR}/lapi.c ${Z8LUA_DIR}/lauxlib.c ${Z8LUA_DIR}/lbaselib.c
    ${Z8LUA_DIR}/lcode.c ${Z8LUA_DIR}/lcorolib.c ${Z8LUA_DIR}/lctype.c
    ${Z8LUA_DIR}/ldblib.c ${Z8LUA_DIR}/ldebug.c ${Z8LUA_DIR}/ldo.c
    ${Z8LUA_DIR}/ldump.c ${Z8LUA_DIR}/lfunc.c ${Z8LUA_DIR}/lgc.c
    ${Z8LUA_DIR}/linit.c ${Z8LUA_DIR}/llex.c ${Z8LUA_DIR}/lmem.c
    ${Z8LUA_DIR}/lobject.c ${Z8LUA_DIR}/lopcodes.c ${Z8LUA_DIR}/loslib.c
    ${Z8LUA_DIR}/lpico8lib.c ${Z8LUA_DIR}/lparser.c ${Z8LUA_DIR}/lstate.c
    ${Z8LUA_DIR}/lstring.c ${Z8LUA_DIR}/lstrlib.c ${Z8LUA_DIR}/ltable.c
    ${Z8LUA_DIR}/ltablib.c ${Z8LUA_DIR}/ltm.c ${Z8LUA_DIR}/lundump.c
    ${Z8LUA_DIR}/lvm.c ${Z8LUA_DIR}/lzio.c)
set_source_files_properties(${Z8LUA_SOURCES} PROPERTIES LANGUAGE CXX)
add_executable(p8vc ${P8VC_SOURCES} ${Z8LUA_SOURCES})
target_compile_features(p8vc PRIVATE cxx_std_17)
target_include_directories(p8vc PRIVATE ../../source ${Z8LUA_DIR})
target_link_libraries(p8vc PRIVATE citro2d citro3d)
target_compile_options(p8vc PRIVATE -Wall -Wextra)
