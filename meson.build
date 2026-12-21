project('pico8-virtual-console', 'cpp', meson_version: '>=0.60')

python = import('python').find_installation()
subdir('vendor/z8lua')
# Both frontends run the same interpreter API and cartridge implementation.
core = files(
    'source/core/LuaHeap.hpp', 'source/core/RestorePoint.cpp', 'source/core/RestorePoint.hpp',
    'source/core/Cartridge.cpp', 'source/core/Cartridge.hpp',
    'source/modules/input/Input.hpp', 'source/modules/input/wrap_input.cpp',
    'source/modules/math/Math.hpp', 'source/modules/math/wrap_math.cpp',
    'source/modules/audio/Audio.hpp', 'source/modules/audio/wrap_audio.cpp',
    'source/modules/audio/Mixer.hpp',
    'source/modules/memory/Memory.hpp', 'source/modules/memory/Memory.cpp',
    'source/modules/memory/wrap_memory.cpp', 'source/modules/graphics/Graphics.hpp',
    'source/modules/graphics/Graphics.cpp', 'source/modules/graphics/wrap_graphics.cpp',
    'source/modules/text/Text.hpp', 'source/modules/text/wrap_text.cpp',
    'source/core/Scheduler.hpp', 'source/core/Machine.cpp', 'source/core/Machine.hpp')
host = executable('native-host', core, 'platform/host/main.cpp',
    include_directories: include_directories('source'),
    dependencies: z8lua_dep, native: true, build_by_default: false,
    override_options: ['cpp_std=c++17', 'optimization=2'])
native = custom_target('native',
    input: files('aux/ctr/CMakeLists.txt', 'aux/ctr/icon.py',
                 'platform/ctr/main.cpp', 'platform/ctr/Menu.hpp', 'platform/ctr/Display.cpp', 'platform/ctr/Display.hpp',
                 'platform/ctr/AudioDevice.cpp', 'platform/ctr/AudioDevice.hpp') + core,
    output: ['p8vc.elf', 'p8vc-icon.png'],
    command: [find_program('aux/ctr/build.sh'), '@PRIVATE_DIR@', '@OUTPUT0@', '@OUTPUT1@', '@INPUT@'],
    depend_files: files('aux/ctr/build.sh') + z8lua_raw_sources, console: true)

runtime_files = files('runtime/diagnostics.lua', 'runtime/stdlib.lua', 'runtime/environment.lua')
if get_option('menu_icons') != ''
  foreach icon : ['resume', 'reset', 'save']
    runtime_files += files(get_option('menu_icons') / ('icon_' + icon + '_00.bclim'))
  endforeach
endif
if get_option('menu_audio') != ''
  foreach cue : ['open', 'move', 'accept', 'back', 'dialog']
    runtime_files += files(get_option('menu_audio') / ('menu_' + cue + '.pcm'))
  endforeach
endif
pack_3dsx = find_program('aux/3dsx/build.sh')
pack_cia = find_program('aux/cia/build.sh')
compiler_files = files(
    'compiler/p8.py',
    'compiler/shrinko8/utils.py', 'compiler/shrinko8/media_utils.py',
    'compiler/shrinko8/pico_defs.py', 'compiler/shrinko8/pico_srcdefs.py',
    'compiler/shrinko8/pico_compress.py', 'compiler/shrinko8/pico_preprocess.py',
    'compiler/shrinko8/pico_tokenize.py', 'compiler/shrinko8/pico_parse.py',
    'compiler/shrinko8/pico_process.py', 'compiler/shrinko8/pico_lint.py',
    'compiler/shrinko8/pico_minify.py', 'compiler/shrinko8/pico_unminify.py',
    'compiler/shrinko8/pico_constfold.py', 'compiler/shrinko8/pico_output.py',
    'compiler/shrinko8/pico_rename.py', 'compiler/shrinko8/pico_export.py',
    'compiler/shrinko8/pico_cart.py')
carts = {}
foreach name, title : {'game': 'Game', 'runtime': 'Starfall', 'graphics': 'Graphics',
                        'audio': 'Audio', 'stdlib': 'Stdlib', 'filters': 'Filters'}
  stem = name == 'runtime' ? 'starfall' : name
  cart_target = custom_target(name == 'runtime' ? 'runtime-cart' : name + '-cart',
      input: name == 'game' ? get_option('cart') : 'carts/' + stem + '.p8',
      output: [stem + '.p8', stem + '.src'],
      command: [python, '-B', files('compiler/p8.py'), '@INPUT@', '@OUTPUT0@', '--debug-source', '@OUTPUT1@'],
      depend_files: compiler_files)
  carts += {name: cart_target[0]}
  inputs = [cart_target[0], cart_target[1]] + runtime_files
  custom_target(name, input: inputs, output: 'p8vc-' + name + '.3dsx',
      command: [pack_3dsx, native[0], native[1], '@OUTPUT@', 'P8VC ' + title, '@INPUT@'],
      depend_files: files('aux/3dsx/build.sh'), build_by_default: name != 'game', console: true)

  if name == 'game' or name == 'runtime'
    # Keep the original counter test slot (0xF8C71) untouched.
    metadata = name == 'game' ? {'TITLE': 'P8VCGame', 'CODE': 'P8VG', 'ID': '0xF8C73'} : {'TITLE': 'P8VCRun', 'CODE': 'P8VR', 'ID': '0xF8C72'}
    spec = configure_file(input: 'aux/cia/title.rsf.in', output: name + '.rsf', configuration: metadata)
    custom_target(name == 'game' ? 'cia' : 'runtime-cia',
        input: inputs, output: 'p8vc-' + name + '.cia',
        command: [pack_cia, '@PRIVATE_DIR@', native[0], native[1], spec,
                  'P8VC ' + title, '@OUTPUT@', '@INPUT@'],
        depend_files: files('aux/cia/build.sh'), console: true)
  endif
endforeach

lua_shell = executable('z8lua-shell', 'tests/z8lua_shell.cpp', dependencies: z8lua_dep,
    native: true, override_options: ['cpp_std=c++17'], build_by_default: false)
test('compiler', python,
     args: ['-B', files('tests/compiler.py'), lua_shell])

lua = find_program('lua5.1', 'luajit', required: false)
reference_carts = {}
if lua.found()
  foreach name : ['runtime', 'graphics', 'audio', 'stdlib']
    stem = name == 'runtime' ? 'starfall' : name
    reference_carts += {name: custom_target('reference-' + name,
        input: 'carts/' + stem + '.p8', output: stem + '.reference.p8',
        command: [python, '-B', files('tests/reference/transpile.py'), '@INPUT@', '@OUTPUT@'],
        depend_files: compiler_files + files('tests/reference/transpile.py'))}
  endforeach
  test('diagnostics', lua, args: ['tests/diagnostics.lua'], workdir: meson.project_source_root())
  test('graphics', lua, args: ['tests/graphics.lua', reference_carts['graphics']], workdir: meson.project_source_root())
  test('memory', lua, args: ['tests/memory.lua'], workdir: meson.project_source_root())
  test('runtime', lua, args: ['tests/runtime.lua', reference_carts['runtime']], workdir: meson.project_source_root())
  test('stdlib', lua, args: ['tests/stdlib.lua', reference_carts['stdlib']], workdir: meson.project_source_root())
  test('audio', lua, args: ['tests/audio.lua', reference_carts['audio']], workdir: meson.project_source_root())
endif

mixer_test = executable('mixer-test', 'tests/mixer.cpp', native: true,
                        override_options: ['cpp_std=c++17', 'b_ndebug=false'], build_by_default: false)
mixer_args = []
if lua.found()
  audio_ram = custom_target('audio-ram', input: reference_carts['audio'], output: 'audio.bin',
    command: [lua, files('tests/audio.lua'), '@INPUT@', '@OUTPUT@'],
    depend_files: runtime_files + files('tests/reference/pico.lua', 'tests/reference/memory.lua',
        'tests/reference/graphics.lua', 'tests/reference/bits.lua', 'tests/reference/text.lua',
        'tests/reference/cartridge.lua', 'tests/reference/numbers.lua', 'tests/reference/transpile.py'),
    env: ['LUA_PATH=' + meson.project_source_root() + '/tests/reference/?.lua;' +
          meson.project_source_root() + '/runtime/?.lua;;'])
  mixer_args = [audio_ram]
endif
test('mixer', mixer_test, args: mixer_args)

audio_renderer = executable('audio-render', 'tests/conformance/render.cpp', 'source/core/Cartridge.cpp',
    include_directories: include_directories('source'),
    native: true, override_options: ['cpp_std=c++17'], build_by_default: false)
test('audio-probes', python,
    args: [files('tests/conformance/suite.py'), '--smoke', '--renderer', audio_renderer])

scheduler_test = executable('scheduler-test', 'tests/scheduler.cpp',
    'source/modules/audio/wrap_audio.cpp', 'source/modules/memory/Memory.cpp',
    include_directories: include_directories('source'),
    dependencies: z8lua_dep, native: true, build_by_default: false,
    override_options: ['cpp_std=c++17', 'b_ndebug=false'])
test('scheduler', scheduler_test)
menu_test = executable('menu-test', 'tests/menu.cpp', native: true, build_by_default: false,
    override_options: ['cpp_std=c++17', 'b_ndebug=false'])
test('menu', menu_test)
test('menu-audio', python, args: ['-B', files('tests/menu_audio.py')])
test('native-replay', python,
    args: ['-B', files('tests/native/check.py'), host, carts['runtime'], carts['graphics'], carts['audio'], carts['stdlib']],
    workdir: meson.project_source_root())

restore_test = executable('restore-test', core, 'tests/restore.cpp',
    include_directories: include_directories('source'), dependencies: z8lua_dep,
    native: true, build_by_default: false, override_options: ['cpp_std=c++17','b_ndebug=false'])
test('restore', restore_test, args: [meson.current_build_dir() / 'test-slots',
     files('tests/native/restore.p8')[0], carts['runtime']], workdir: meson.project_source_root())
