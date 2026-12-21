# PICO-8 Virtual Console for Nintendo 3DS

An unofficial project to run PICO-8 cartridges on Nintendo 3DS using
[LÖVE Potion](https://github.com/lovebrew/lovepotion). The goal is to turn
a `.p8` cartridge into a standalone title with its own HOME Menu icon and
save data.

## First milestone

The `cia` target packages a Lua counter demo that boots from
`romfs:/game/main.lua`. Installation, input, exit and persistence have been
tested in Azahar 2127.1.1. Physical 3DS testing is still pending.

## Roadmap

1. Verify RomFS loading and persistent storage on a 3DS.
2. Add a desktop test host, cartridge parser and PICO-8 Lua translator.
3. Implement the cartridge environment, memory, graphics, controls and audio.
4. Package games with a command-line builder, then add a cross-platform Qt GUI.

## Build LÖVE Potion for 3DS

The build patches LÖVE Potion 3.0.2 to mount the embedded game for
installed titles, use the SD card for saves and allow exiting with audio
disabled. The PICO-8 compatibility layer is still to come.

On an Arch-based Toolbx container named `devkitpro` with the devkitPro
pacman repositories configured, install the build dependencies once:

```sh
toolbox run --container devkitpro sudo pacman -S --needed \
  git cmake ninja patch pkgconf tar curl libarchive python-pillow 3ds-dev 3ds-liblua51 3ds-curl 3ds-lz4 \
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

The target publishes three files:

- `build/meson/lovepotion.elf` is the linked ARM executable.
- `build/meson/lovepotion.3dsx` targets the Homebrew Launcher.
- `build/meson/lovepotion-assets.tar` contains the runtime RomFS and icon.

For subsequent builds, run `meson compile -C build/meson`. LÖVE Potion is
the default target. To refetch the sources and rebuild from scratch, run
`meson setup --wipe build/meson` before compiling.

## Build and test the CIA

After Meson setup, run:

```sh
meson compile -C build/meson cia
```

This opt-in target downloads SHA-256-verified Linux x86-64 releases of
makerom 0.19.0 and bannertool 1.2.3. It embeds the Lua files in
`tests/romfs/` alongside the runtime assets. Editing the Lua files only
requires repackaging.

Install `build/meson/p8vc-test.cia` in Azahar or on a homebrew-enabled 3DS.
The test uses a fixed title ID of `000400000F8C7100`. Check for a conflicting
installed title before installing. The package uses the LÖVE Potion icon
and a silent banner. Audio is disabled for this test.

1. Launch **P8VC Test** and check for **hello from romfs!** on the top screen.
2. Press **A** and check that the counter increments and the bottom screen
   confirms the save.
3. Press **START** to quit, then relaunch and verify the same count appears.

The counter lives at `sdmc:/3ds/p8vc/p8vc-romfs-test/counter.txt`.
