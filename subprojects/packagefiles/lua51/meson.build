project('lua51', 'c', version: '5.1.5')
lib = static_library('lua51',
  'src/lapi.c', 'src/lauxlib.c', 'src/lbaselib.c', 'src/lcode.c', 'src/ldblib.c',
  'src/ldebug.c', 'src/ldo.c', 'src/ldump.c', 'src/lfunc.c', 'src/lgc.c',
  'src/linit.c', 'src/liolib.c', 'src/llex.c', 'src/lmathlib.c', 'src/lmem.c',
  'src/loadlib.c', 'src/lobject.c', 'src/lopcodes.c', 'src/loslib.c', 'src/lparser.c',
  'src/lstate.c', 'src/lstring.c', 'src/lstrlib.c', 'src/ltable.c', 'src/ltablib.c',
  'src/ltm.c', 'src/lundump.c', 'src/lvm.c', 'src/lzio.c',
  override_options: ['optimization=2'], c_args: ['-DLUA_USE_POSIX'], build_by_default: false)
lua_dep = declare_dependency(link_with: lib, include_directories: include_directories('src'))
