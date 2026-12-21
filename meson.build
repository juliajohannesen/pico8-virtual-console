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

custom_target(
  'cia',
  input: [lovepotion[0], lovepotion[2], 'aux/cia/test.rsf',
          'tests/romfs/conf.lua', 'tests/romfs/main.lua'],
  output: 'p8vc-test.cia',
  command: [find_program('aux/cia/build.sh'), '@PRIVATE_DIR@', '@INPUT@', '@OUTPUT@'],
  console: true,
)
