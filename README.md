# PICO-8 Virtual Console for Nintendo 3DS

An unofficial project to run PICO-8 cartridges on Nintendo 3DS using
[LÖVE Potion](https://github.com/lovebrew/lovepotion). The goal is to turn
a `.p8` cartridge into a standalone title with its own HOME Menu icon and
save data.

## First milestone

Build a small installable `.cia` that loads `romfs:/game/main.lua` on
launch. The test app should display a counter, increment it when the player
presses A, and restore its value after a full exit and relaunch.

## Roadmap

1. Verify RomFS loading and persistent storage on a 3DS.
2. Add a desktop test host, cartridge parser and PICO-8 Lua translator.
3. Implement the cartridge environment, memory, graphics, controls and audio.
4. Package games with a command-line builder, then add a cross-platform Qt GUI.

## Build LÖVE Potion for 3DS

The current build produces the upstream LÖVE Potion 3.0.2 runtime. The
PICO-8 compatibility layer and CIA packaging are still to come.

On an Arch-based Toolbx container named `devkitpro` with the devkitPro
pacman repositories configured, install the build dependencies once:

```sh
toolbox run --container devkitpro sudo pacman -S --needed \
  git cmake ninja patch pkgconf 3ds-dev 3ds-liblua51 3ds-curl 3ds-lz4 \
  3ds-physfs 3ds-libvorbisidec 3ds-libmodplug 3ds-box2d 3ds-libjpeg-turbo \
  3ds-libpng 3ds-zlib 3ds-libogg
```

Install Meson 0.60 or newer and Ninja on the host. From the repository
root, configure once and build the `lovepotion` target:

```sh
meson setup build/meson
meson compile -C build/meson lovepotion
```

Meson runs the 3DS build in the `devkitpro` toolbox. The first build fetches
pinned LÖVE Potion and lua-https commits, then uses upstream CMake to
cross-compile the runtime. The sources and intermediate files stay in the
target's private build directory.

The target publishes two files for later packaging steps:

- `build/meson/lovepotion.elf` is the linked ARM executable.
- `build/meson/lovepotion.3dsx` runs from the Homebrew Launcher.

For subsequent builds, run `meson compile -C build/meson`. LÖVE Potion is
the default target. To refetch the sources and rebuild from scratch, run
`meson setup --wipe build/meson` before compiling.
