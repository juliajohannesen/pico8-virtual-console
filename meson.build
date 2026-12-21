project('pico8-virtual-console', 'cpp', meson_version: '>=0.60')

# Let upstream CMake handle cross-compilation. Meson owns the artifacts
# that downstream targets (such as CIA packaging) will consume.
lovepotion = custom_target(
  'lovepotion',
  input: ['aux/lovepotion/romfs.patch', 'runtime/audio/mixer.hpp', 'runtime/audio/ndsp.hpp'],
  output: ['lovepotion.elf', 'lovepotion.3dsx', 'lovepotion-assets.tar'],
  command: [find_program('aux/lovepotion/build.sh'), '@PRIVATE_DIR@', '@OUTPUT0@', '@OUTPUT1@',
            '@INPUT0@', '@OUTPUT2@', '@INPUT1@', '@INPUT2@'],
  build_by_default: true,
  console: true,
)

test_spec = configure_file(
  input: 'aux/cia/title.rsf.in', output: 'test.rsf',
  configuration: {'TITLE': 'P8VCTest', 'CODE': 'P8VT', 'ID': '0xF8C71'},
)
runtime_spec = configure_file(
  input: 'aux/cia/title.rsf.in', output: 'runtime.rsf',
  configuration: {'TITLE': 'P8VCRun', 'CODE': 'P8VR', 'ID': '0xF8C72'},
)
cia_builder = [find_program('aux/cia/build.sh'), '@PRIVATE_DIR@', lovepotion[0], lovepotion[2]]
custom_target(
  'cia',
  input: ['tests/romfs/conf.lua', 'tests/romfs/main.lua'],
  output: 'p8vc-test.cia',
  command: cia_builder + [test_spec, 'P8VC Test', '@OUTPUT@', '@INPUT@'],
  console: true,
)

python = import('python').find_installation()
cart = custom_target(
  'transpile',
  input: 'carts/starfall.p8',
  output: 'starfall.p8',
  command: [python, files('compiler/p8.py'), '@INPUT@', '@OUTPUT@'],
)
runtime_files = ['runtime/diagnostics.lua', 'runtime/conf.lua', 'runtime/main.lua', 'runtime/pico.lua', 'runtime/stdlib.lua', 'runtime/bits.lua', 'runtime/text.lua',
        'runtime/cartridge.lua', 'runtime/memory.lua', 'runtime/graphics.lua']
selected_cart = custom_target(
  'game-cart',
  input: get_option('cart'),
  output: ['game.p8', 'game.src'],
  command: [python, files('compiler/p8.py'), '@INPUT@', '@OUTPUT0@', '--debug-source', '@OUTPUT1@'],
)
custom_target(
  'game',
  input: runtime_files + [selected_cart],
  output: 'p8vc-game.3dsx',
  command: [find_program('aux/3dsx/build.sh'), lovepotion[0], lovepotion[2], '@OUTPUT@',
            'P8VC Game', '@INPUT@'],
  console: true,
)
starfall_files = runtime_files + [cart]
graphics_cart = custom_target(
  'graphics-cart',
  input: 'carts/graphics.p8',
  output: 'graphics.p8',
  command: [python, files('compiler/p8.py'), '@INPUT@', '@OUTPUT@'],
)
custom_target(
  'graphics',
  input: runtime_files + [graphics_cart],
  output: 'p8vc-graphics.3dsx',
  command: [find_program('aux/3dsx/build.sh'), lovepotion[0], lovepotion[2], '@OUTPUT@',
            'P8VC Graphics', '@INPUT@'],
  build_by_default: true,
  console: true,
)
audio_cart = custom_target(
  'audio-cart',
  input: 'carts/audio.p8',
  output: 'audio.p8',
  command: [python, files('compiler/p8.py'), '@INPUT@', '@OUTPUT@'],
)
custom_target(
  'audio',
  input: runtime_files + [audio_cart],
  output: 'p8vc-audio.3dsx',
  command: [find_program('aux/3dsx/build.sh'), lovepotion[0], lovepotion[2], '@OUTPUT@',
            'P8VC Audio', '@INPUT@'],
  build_by_default: true,
  console: true,
)
stdlib_cart = custom_target(
  'stdlib-cart',
  input: 'carts/stdlib.p8',
  output: 'stdlib.p8',
  command: [python, files('compiler/p8.py'), '@INPUT@', '@OUTPUT@'],
)
custom_target(
  'stdlib',
  input: runtime_files + [stdlib_cart],
  output: 'p8vc-stdlib.3dsx',
  command: [find_program('aux/3dsx/build.sh'), lovepotion[0], lovepotion[2], '@OUTPUT@',
            'P8VC Stdlib', '@INPUT@'],
  build_by_default: true,
  console: true,
)
custom_target(
  'runtime',
  input: starfall_files,
  output: 'p8vc-runtime.3dsx',
  command: [find_program('aux/3dsx/build.sh'), lovepotion[0], lovepotion[2], '@OUTPUT@', 'P8VC Starfall', '@INPUT@'],
  build_by_default: true,
  console: true,
)

custom_target(
  'runtime-cia',
  input: starfall_files,
  output: 'p8vc-runtime.cia',
  command: cia_builder + [runtime_spec, 'P8VC Starfall', '@OUTPUT@', '@INPUT@'],
  console: true,
)

lua = find_program('lua5.1', 'luajit', required: false)
if lua.found()
  test('diagnostics', lua, args: ['tests/diagnostics.lua'], workdir: meson.project_source_root())
  test('graphics', lua, args: ['tests/graphics.lua', graphics_cart], workdir: meson.project_source_root())
  test('memory', lua, args: ['tests/memory.lua'], workdir: meson.project_source_root())
  test('runtime', lua, args: ['tests/runtime.lua', cart], workdir: meson.project_source_root())
endif

test('transpiler', python,
     args: ['-B', files('tests/transpiler.py')] + (lua.found() ? [lua.full_path()] : []))

if lua.found()
  test('stdlib', lua, args: ['tests/stdlib.lua', stdlib_cart], workdir: meson.project_source_root())
  test('audio', lua, args: ['tests/audio.lua', audio_cart], workdir: meson.project_source_root())
endif
has_cpp = add_languages('cpp', native: true, required: false)
if has_cpp
  mixer_test = executable('mixer-test', 'tests/mixer.cpp', native: true,
                          override_options: ['cpp_std=c++17', 'b_ndebug=false'], build_by_default: false)
  mixer_args = []
  if lua.found()
    audio_ram = custom_target('audio-ram', input: audio_cart, output: 'audio.bin',
      command: [lua, files('tests/audio.lua'), '@INPUT@', '@OUTPUT@'],
      depend_files: runtime_files, env: ['LUA_PATH=' + meson.project_source_root() + '/runtime/?.lua;;'])
    mixer_args = [audio_ram]
  endif
  test('mixer', mixer_test, args: mixer_args)
endif

if has_cpp and lua.found()
  audio_renderer = executable('audio-render', 'tests/conformance/render.cpp',
    native: true, override_options: ['cpp_std=c++17'], build_by_default: false)
  test('audio-probes', python,
    args: [files('tests/conformance/suite.py'), '--smoke', '--renderer', audio_renderer,
           '--lua', lua.full_path()])
endif

# Both frontends run the same interpreter API and cartridge implementation.
core = files(
    'source/core/Cartridge.cpp', 'source/core/Cartridge.hpp',
    'source/modules/input/Input.hpp', 'source/modules/input/wrap_input.cpp',
    'source/modules/math/Math.hpp', 'source/modules/math/wrap_math.cpp',
    'source/modules/audio/Audio.hpp', 'source/modules/audio/wrap_audio.cpp',
    'runtime/audio/mixer.hpp',
    'source/modules/memory/Memory.hpp', 'source/modules/memory/Memory.cpp',
    'source/modules/memory/wrap_memory.cpp', 'source/modules/graphics/Graphics.hpp',
    'source/modules/graphics/Graphics.cpp', 'source/modules/graphics/wrap_graphics.cpp',
    'source/modules/text/Text.hpp', 'source/modules/text/wrap_text.cpp',
    'source/core/Scheduler.hpp', 'source/core/Machine.cpp', 'source/core/Machine.hpp')
embedded_lua = dependency('lua5.1', native: true, required: false)
if not embedded_lua.found()
  embedded_lua = subproject('lua51').get_variable('lua_dep')
endif
host = executable('native-host', core, 'platform/host/main.cpp',
    include_directories: include_directories('source', 'runtime'),
    dependencies: embedded_lua, native: true, build_by_default: false,
    override_options: ['cpp_std=c++17', 'optimization=2'])
native = custom_target('native',
    input: files('aux/ctr/CMakeLists.txt', 'aux/ctr/icon.py',
                 'platform/ctr/main.cpp', 'platform/ctr/Display.cpp', 'platform/ctr/Display.hpp',
                 'platform/ctr/AudioDevice.cpp', 'platform/ctr/AudioDevice.hpp') + core,
    output: ['p8vc.elf', 'p8vc-assets.tar'],
    command: [find_program('aux/ctr/build.sh'), '@PRIVATE_DIR@', '@OUTPUT0@', '@OUTPUT1@', '@INPUT@'],
    console: true)
native_runtime = ['runtime/diagnostics.lua', 'runtime/stdlib.lua', 'runtime/environment.lua']
custom_target('native-game', input: native_runtime + [selected_cart],
    output: 'p8vc-native.3dsx',
    command: [find_program('aux/3dsx/build.sh'), native[0], native[1], '@OUTPUT@', 'P8VC Native', '@INPUT@'],
    console: true)

scheduler_test = executable('scheduler-test', 'tests/scheduler.cpp',
    'source/modules/audio/wrap_audio.cpp', 'source/modules/memory/Memory.cpp',
    include_directories: include_directories('source', 'runtime'),
    dependencies: embedded_lua, native: true, build_by_default: false,
    override_options: ['cpp_std=c++17', 'b_ndebug=false'])
test('scheduler', scheduler_test)
test('native-replay', python,
    args: ['-B', files('tests/native/check.py'), host, cart, graphics_cart, audio_cart, stdlib_cart],
    workdir: meson.project_source_root())
