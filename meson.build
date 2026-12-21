project('pico8-virtual-console', meson_version: '>=0.60')

# Let upstream CMake handle cross-compilation. Meson owns the artifacts
# that downstream targets (such as CIA packaging) will consume.
lovepotion = custom_target(
  'lovepotion',
  input: 'aux/lovepotion/romfs.patch',
  output: ['lovepotion.elf', 'lovepotion.3dsx', 'lovepotion-assets.tar'],
  command: [find_program('aux/lovepotion/build.sh'), '@PRIVATE_DIR@', '@OUTPUT0@', '@OUTPUT1@',
            '@INPUT@', '@OUTPUT2@'],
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
runtime_files = ['runtime/conf.lua', 'runtime/main.lua', 'runtime/pico.lua', 'runtime/bits.lua', 'runtime/text.lua',
        'runtime/cartridge.lua', 'runtime/memory.lua', 'runtime/graphics.lua']
game = runtime_files + [cart]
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
custom_target(
  'runtime',
  input: game,
  output: 'p8vc-runtime.3dsx',
  command: [find_program('aux/3dsx/build.sh'), lovepotion[0], lovepotion[2], '@OUTPUT@', 'P8VC Starfall', '@INPUT@'],
  build_by_default: true,
  console: true,
)

custom_target(
  'runtime-cia',
  input: game,
  output: 'p8vc-runtime.cia',
  command: cia_builder + [runtime_spec, 'P8VC Starfall', '@OUTPUT@', '@INPUT@'],
  console: true,
)

lua = find_program('lua5.1', 'luajit', required: false)
if lua.found()
  test('graphics', lua, args: ['tests/graphics.lua', graphics_cart], workdir: meson.project_source_root())
  test('memory', lua, args: ['tests/memory.lua'], workdir: meson.project_source_root())
  test('runtime', lua, args: ['tests/runtime.lua', cart], workdir: meson.project_source_root())
endif

test('transpiler', python,
     args: ['-B', files('tests/transpiler.py')] + (lua.found() ? [lua.full_path()] : []))
