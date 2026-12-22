# Standalone package builder

`build.py` is the normal desktop build engine. It uses the existing PICO-8
preprocessor and HOME artwork generator, stages `builder/runtime/arm/p8vc.elf`,
and invokes the bundled host packaging tools directly. It does **not** invoke
Meson, Ninja, Toolbx, CMake, devkitARM, a shell, or a network downloader.

The Qt controller runs this driver with Python and keeps the existing process
cancellation, artifact validation, export, and overwrite behavior. It also runs
`cart_info.py` beside this driver to probe a selected cartridge's title,
byline and HOME icon preview. `cart_info.py` only reads the cartridge (it never
executes its Lua) and writes nothing except the optional `--icon-out` PNG. The output
names remain `p8vc-game.cia`, `p8vc-runtime.cia`, and their `.3dsx` equivalents
in the working directory. Interactive Qt builds run in a private temporary
directory and prompt for where to save each package; `--build` with an explicit
`--build-dir` keeps the old working-directory layout. `p8vc-standalone.json`
records the runtime hash and produced artifacts. Packages are staged in a
temporary directory and moved into place only after the packaging tool succeeds.

From a source checkout, for example:

```sh
python3 -B builder/standalone/build.py \
  --cart carts/stdlib.p8 --build-dir build/standalone \
  --formats cia 3dsx --title Stdlib --publisher P8VC \
  --internal-title P8VCGame --product-code P8VG --unique-id 0xF8C73 \
  --vc-candidate
```

Every CIA embeds the PICO-8 startup chime. `--vc-candidate` only adds the
experimental USA English Virtual Console plaque to the HOME banner.

Python and Pillow must already be available when running directly from a
checkout. A Windows application packaged with the layout below supplies them,
so users do not install Python. `P8VC_MAKEROM`, `P8VC_BANNERTOOL`, `P8VC_3DSXTOOL`, and
`P8VC_SCREEN_CAPTURE` are maintainer overrides; normal builds need none of them.

## Application bundle layout

The driver resolves its resource root from `__file__`. A packaged application
uses this layout beside the executable:

```text
p8vc-builder[.exe]
python/                         # Windows embeddable Python plus Pillow
resources/
  aux/cia/                     # Existing artwork/audio assets and Python modules
  compiler/                    # p8.py and shrinko8
  runtime/                     # environment.lua, stdlib.lua, diagnostics.lua
    icons/                     # Default LA4 BCLIM menu icons (resume, reset, save)
  builder/
    standalone/build.py
    standalone/cart_info.py
    runtime/
      arm/p8vc.elf
      arm/p8vc-icon.png
      tools/windows-x86_64/
        makerom.exe
        bannertool.exe
        3dsxtool.exe
        screen-capture.exe     # Optional; label/standby art is the logged fallback
```

At startup the application looks for this bundle beside the executable
(Windows) or in `../lib/p8vc-builder/` (AppImage, with `python/bin/python3`)
and, when found, uses its driver and Python instead of the source tree.
`packaging/README.md` describes how the AppImage and Windows zip are built.
The resource directories should mirror the checkout rather than copying only
`build.py`, because the preprocessor and artwork generator import their existing
modules and data files.

`builder/runtime/tools/linux-x86_64` contains the corresponding development
bundle used by the integration test. A missing screen-capture helper does not
block packaging; the driver explicitly logs that it is using cartridge label or
standby artwork instead of a live 60-frame capture.

## Refreshing the prebuilt runtime (maintainers only)

The checked-in ELF is the current ARM runtime with debug sections removed and
its symbol table retained for `3dsxtool`. Rebuild it only when the runtime
sources change; ordinary cartridge builds never run these commands:

```sh
meson setup build/runtime-dist
meson compile -C build/runtime-dist native screen-capture
cp build/runtime-dist/p8vc.elf builder/runtime/arm/p8vc.elf
toolbox run --container devkitpro \
  arm-none-eabi-objcopy --strip-debug builder/runtime/arm/p8vc.elf
cp build/runtime-dist/p8vc-icon.png builder/runtime/arm/p8vc-icon.png
cp build/runtime-dist/screen-capture builder/runtime/tools/linux-x86_64/screen-capture
strip builder/runtime/tools/linux-x86_64/screen-capture
```

The application's `--meson-build` option retains the former full-source pipeline
for maintainer comparisons. It is not used by default.

## Bundled host tools

- **makerom 0.19.0**, unmodified Ubuntu x86-64 release binary from
  `3DSGuy/Project_CTR`; MIT license in `makerom-LICENSE.txt` beside the binary.
- **bannertool 1.2.3**, unmodified Linux x86-64 release binary from
  `carstene1ns/3ds-bannertool`; license in `bannertool-LICENSE.txt`.
- **3dsxtool**, unmodified devkitPro binary from the existing build container;
  upstream source: <https://github.com/devkitPro/3dstools>.
- **screen-capture**, this project's host frontend, built from the same runtime
  sources as the bundled ARM ELF.

Normal package builds use only local files and perform no downloads.
