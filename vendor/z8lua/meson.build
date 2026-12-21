sources = [
  'lapi.c', 'lauxlib.c', 'lbaselib.c', 'lcode.c', 'lcorolib.c', 'lctype.c',
  'ldblib.c', 'ldebug.c', 'ldo.c', 'ldump.c', 'lfunc.c', 'lgc.c', 'linit.c',
  'liolib.c', 'llex.c', 'lmem.c', 'loadlib.c', 'lobject.c', 'lopcodes.c',
  'loslib.c', 'lpico8lib.c', 'lparser.c', 'lstate.c', 'lstring.c', 'lstrlib.c',
  'ltable.c', 'ltablib.c', 'ltm.c', 'lundump.c', 'lvm.c', 'lzio.c',
]

z8lua_raw_sources = files(sources)
generated = []
foreach src : sources
  generated += configure_file(input: src, output: src.substring(0, -2) + '.cpp', copy: true)
endforeach

z8lua_lib = static_library('z8lua', generated, native: true,
  include_directories: include_directories('.'),
  override_options: ['cpp_std=c++17', 'optimization=2', 'warning_level=0'])

z8lua_dep = declare_dependency(
  link_with: z8lua_lib,
  include_directories: include_directories('.'))
