project('pico8-virtual-console', meson_version: '>=0.60')

# Let upstream CMake handle cross-compilation. Meson owns the artifacts
# that downstream targets (such as CIA packaging) will consume.
lovepotion = custom_target(
  'lovepotion',
  output: ['lovepotion.elf', 'lovepotion.3dsx'],
  command: [find_program('aux/lovepotion/build.sh'), '@PRIVATE_DIR@', '@OUTPUT0@', '@OUTPUT1@'],
  build_by_default: true,
  console: true,
)
