project('pico8-virtual-console', 'cpp',
    version: '0.1.0', # x-release-please-version
    license: 'EUPL-1.2',
    meson_version: '>=0.60')

python = import('python').find_installation()
subdir('vendor/z8lua')
# Both frontends run the same interpreter API and cartridge implementation.
core = files(
    'source/core/LuaHeap.hpp', 'source/core/RestorePoint.cpp', 'source/core/RestorePoint.hpp',
    'source/core/Cartridge.cpp', 'source/core/Cartridge.hpp', 'source/core/Charset.hpp',
    'source/core/SaveData.cpp', 'source/core/SaveData.hpp',
    'source/modules/input/Input.hpp', 'source/modules/input/wrap_input.cpp',
    'source/modules/math/Math.hpp', 'source/modules/math/wrap_math.cpp',
    'source/modules/audio/Audio.hpp', 'source/modules/audio/wrap_audio.cpp',
    'source/modules/audio/Mixer.hpp',
    'source/modules/memory/Memory.hpp', 'source/modules/memory/Memory.cpp',
    'source/modules/memory/wrap_memory.cpp', 'source/modules/graphics/Graphics.hpp',
    'source/modules/graphics/Graphics.cpp', 'source/modules/graphics/wrap_graphics.cpp',
    'source/modules/text/Text.hpp', 'source/modules/text/Symbols.hpp', 'source/modules/text/wrap_text.cpp',
    'source/core/Scheduler.hpp', 'source/core/Machine.cpp', 'source/core/Machine.hpp')
host = executable('native-host', core, 'platform/host/main.cpp',
    include_directories: include_directories('source'),
    dependencies: z8lua_dep, native: true, build_by_default: false,
    override_options: ['cpp_std=c++17', 'optimization=2'])
screen_capture = executable('screen-capture', core, 'platform/host/screen.cpp',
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

runtime_dir = meson.project_source_root() / 'runtime'
runtime_files = files('runtime/diagnostics.lua', 'runtime/stdlib.lua', 'runtime/environment.lua')
menu_icons_dir = get_option('menu_icons') != '' ? get_option('menu_icons') : runtime_dir / 'icons'
foreach icon : ['resume', 'reset', 'save']
  runtime_files += files(menu_icons_dir / ('icon_' + icon + '_00.bclim'))
endforeach
if get_option('menu_audio') != ''
  foreach cue : ['open', 'move', 'accept', 'back', 'dialog']
    runtime_files += files(get_option('menu_audio') / ('menu_' + cue + '.pcm'))
  endforeach
endif
pack_3dsx = find_program('aux/3dsx/build.sh')
pack_cia = find_program('aux/cia/build.sh')
# Keep the host-only test setup usable without Toolbx or Pillow.
toolbox = find_program('toolbox', required: false)
renderer = toolbox.found() ? [toolbox, 'run', '--container', 'devkitpro', 'python'] : [python]
presentation = files('aux/cia/presentation.py')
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

metadata_py = files('aux/cia/metadata.py')[0]
game_metadata_run = run_command(python, '-B', metadata_py, 'resolve', '--mode', 'game',
    '--game-title=' + get_option('game_title'),
    '--cia-title=' + get_option('cia_title'),
    '--game-publisher=' + get_option('game_publisher'),
    '--game-internal-title=' + get_option('game_internal_title'),
    '--game-product-code=' + get_option('game_product_code'),
    '--game-unique-id=' + get_option('game_unique_id'),
    check: false)
if game_metadata_run.returncode() != 0
  error('Invalid game metadata:\n' + game_metadata_run.stderr().strip())
endif
game_metadata = game_metadata_run.stdout().split('\n')
if game_metadata.length() < 5
  error('aux/cia/metadata.py did not return complete game metadata')
endif
game_display_title = game_metadata[0]
game_publisher = game_metadata[1]
game_internal_title = game_metadata[2]
game_product_code = game_metadata[3]
game_unique_id = game_metadata[4]

runtime_metadata_run = run_command(python, '-B', metadata_py, 'resolve', '--mode', 'runtime',
    check: false)
if runtime_metadata_run.returncode() != 0
  error('Invalid runtime metadata:\n' + runtime_metadata_run.stderr().strip())
endif
runtime_metadata = runtime_metadata_run.stdout().split('\n')
if runtime_metadata.length() < 5
  error('aux/cia/metadata.py did not return complete runtime metadata')
endif
runtime_display_title = runtime_metadata[0]
runtime_publisher = runtime_metadata[1]
runtime_internal_title = runtime_metadata[2]
runtime_product_code = runtime_metadata[3]
runtime_unique_id = runtime_metadata[4]

# A custom game icon applies only to the selected game's CIA HOME Menu entry.
# The 3DSX/HBL icon remains the generated project icon from aux/ctr/icon.py.
game_custom_icon = []
if get_option('game_icon') != ''
  game_custom_icon = custom_target('game-custom-icon',
      input: get_option('game_icon'),
      output: 'game-custom-icon.png',
      command: renderer + ['-B', files('aux/cia/icon.py'), '@INPUT@', '@OUTPUT@'],
      depend_files: files('aux/cia/icon.py'), console: true)
endif

carts = {}
cart_targets = [] # newer Meson does not build these from test arguments alone
foreach name, title : {'game': 'Game', 'runtime': 'Starfall', 'graphics': 'Graphics',
                        'audio': 'Audio', 'stdlib': 'Stdlib', 'filters': 'Filters'}
  stem = name == 'runtime' ? 'starfall' : name
  cart_target = custom_target(name == 'runtime' ? 'runtime-cart' : name + '-cart',
      input: name == 'game' ? get_option('cart') : 'carts/' + stem + '.p8',
      output: [stem + '.p8', stem + '.src'],
      command: [python, '-B', files('compiler/p8.py'), '@INPUT@', '@OUTPUT0@',
                '--debug-source', '@OUTPUT1@', '--depfile', '@DEPFILE@'],
      depfile: stem + '.d',
      depend_files: compiler_files)
  carts += {name: cart_target[0]}
  cart_targets += cart_target
  inputs = [cart_target[0], cart_target[1]] + runtime_files
  if name == 'game'
    display_title = game_display_title
    publisher = game_publisher
    metadata = {'TITLE': game_internal_title, 'PRODUCT_CODE': game_product_code, 'UNIQUE_ID': game_unique_id}
  elif name == 'runtime'
    display_title = runtime_display_title
    publisher = runtime_publisher
    metadata = {'TITLE': runtime_internal_title, 'PRODUCT_CODE': runtime_product_code, 'UNIQUE_ID': runtime_unique_id}
  else
    display_title = 'P8VC ' + title
    publisher = 'P8VC'
  endif
  custom_target(name, input: inputs, output: 'p8vc-' + name + '.3dsx',
      command: [pack_3dsx, native[0], native[1], '@OUTPUT@', display_title, publisher, '@INPUT@'],
      depend_files: files('aux/3dsx/build.sh'), build_by_default: name != 'game', console: true)

  if name == 'game' or name == 'runtime'
    # Keep the original counter test slot (0xF8C71) untouched.
    spec = configure_file(input: 'aux/cia/title.rsf.in', output: name + '.rsf', configuration: metadata)
    screen = custom_target(name + '-screen',
        input: cart_target[0],
        output: name + '-screen.raw',
        command: [screen_capture, runtime_dir, '@INPUT@', '60', '@OUTPUT@'])
    banner_files = files('aux/cia/banner.py', 'aux/cia/banner.cgfx-header',
                         'aux/cia/vc-icon-frame.png', 'aux/cia/vc.cgfx-header', 'aux/cia/vc-ue.cgfx-header',
                         'aux/cia/common2.la8', 'aux/cia/fonts/NunitoSans-Variable.ttf')
    home = custom_target(name + '-presentation',
        input: [cart_target[0], screen],
        output: [name + '-icon.png', name + '-banner.png', name + '-title.json',
                 name + '-banner.cgfx', name + '-banner-left.png', name + '-banner-right.png',
                 name + '-banner-ue.cgfx'],
        command: renderer + ['-B', presentation, '@INPUT0@', name, '--profile', name,
                             '--screen', '@INPUT1@',
                             '--title=' + display_title,
                             '--publisher=' + publisher],
        depend_files: presentation + banner_files + compiler_files)
    banner_args = ['-ueci', home[6], '-a', files('aux/cia/pico8-startup.wav')[0]]
    cia_icon = home[0]
    if name == 'game' and get_option('game_icon') != ''
      cia_icon = game_custom_icon[0]
    endif
    custom_target(name == 'game' ? 'cia' : 'runtime-cia',
        input: inputs, output: 'p8vc-' + name + '.cia',
        command: [pack_cia, '@PRIVATE_DIR@', native[0], spec, '@OUTPUT@',
                  cia_icon, home[3], home[2]] + banner_args + ['@INPUT@'],
        depend_files: files('aux/cia/build.sh', 'aux/cia/pico8-startup.wav'), console: true)
  endif
endforeach

lua_shell = executable('z8lua-shell', 'tests/z8lua_shell.cpp', dependencies: z8lua_dep,
    native: true, override_options: ['cpp_std=c++17'], build_by_default: false)
test('compiler', python,
     args: ['-B', files('tests/compiler.py'), lua_shell])
test('backend-metadata', python,
     args: ['-B', files('tests/backend_metadata.py')])
test('standalone-build', python,
     args: ['-B', files('tests/standalone_build.py')], timeout: 120)
test('cart-info', python,
     args: ['-B', files('tests/cart_info.py')])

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
test('cia-presentation', python, args: ['-B', files('tests/cia_presentation.py')])
test('native-replay', python,
    args: ['-B', files('tests/native/check.py'), host, carts['runtime'], carts['graphics'], carts['audio'], carts['stdlib']],
    depends: cart_targets, workdir: meson.project_source_root())

restore_test = executable('restore-test', core, 'tests/restore.cpp',
    include_directories: include_directories('source'), dependencies: z8lua_dep,
    native: true, build_by_default: false, override_options: ['cpp_std=c++17','b_ndebug=false'])
test('restore', restore_test, args: [meson.current_build_dir() / 'test-slots',
     files('tests/native/restore.p8')[0], files('tests/native/flip_restore.p8')[0], carts['runtime']],
     depends: cart_targets, workdir: meson.project_source_root())

if get_option('builder').enabled()
  subdir('builder')
endif
