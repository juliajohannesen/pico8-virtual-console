# Development

## Layout

| Path | Contents |
| --- | --- |
| `source/core` | Cart loading, interpreter, scheduler, restore points, saves |
| `source/modules` | Memory, graphics, text, audio, maths and input; `wrap_*.cpp` exposes them to Lua |
| `runtime` | Lua helpers loaded before the cart, and menu icons |
| `platform/ctr` | 3DS frontend: display, input, menu, NDSP audio |
| `platform/host` | Headless frontend for tests and banner screenshots |
| `compiler` | Cart preprocessing with shrinko8 |
| `aux/cia`, `aux/3dsx` | Icons, banners and packaging |
| `builder` | Qt app, [standalone build driver](../builder/standalone/README.md) and prebuilt 3DS runtime |
| `packaging` | [AppImage, Windows zip and releases](../packaging/README.md) |
| `tests/reference` | Older Lua implementation the C++ runtime is compared with |

## Tests

These need Meson 0.60+, Ninja, a C++17 compiler, pkg-config, Python 3.8+ and
Pillow. No 3DS toolchain is required.

```sh
meson setup build/meson
meson test -C build/meson --print-errorlogs
```

- With Lua 5.1 or LuaJIT installed, the reference tests run too.
- With Qt 6 installed, `-Dbuilder=enabled` adds the desktop app and its tests.

## Building the 3DS runtime

The desktop app uses the prebuilt runtime in `builder/runtime/arm`, so this is
only needed when changing the runtime. It builds in a Toolbx container named
`devkitpro`: an Arch-based container with
[devkitPro's pacman repositories](https://devkitpro.org/wiki/devkitPro_pacman)
set up.

```sh
toolbox run --container devkitpro sudo pacman -S --needed \
  cmake ninja pkgconf curl libarchive python-pillow 3ds-dev
meson compile -C build/meson
```

Then [refresh the prebuilt copy](../builder/standalone/README.md#refreshing-the-prebuilt-runtime-maintainers-only)
so that packages include the change.

| Target | Result in `build/meson` |
| --- | --- |
| `game`, `cia` | `p8vc-game.3dsx`, `p8vc-game.cia` |
| `runtime`, `runtime-cia` | Starfall, the demo game |
| `graphics`, `audio`, `filters`, `stdlib` | Test carts as 3DSX |

`game` and `cia` build the cart chosen with
`meson configure build/meson -Dcart=path/to/cart.p8`. `meson_options.txt` lists
the other options. Unlike the desktop app, Meson gives every cart the same title
ID unless you set `game_unique_id`, so installing one replaces the last.

### Menu sounds

The pause menu is silent by default. To add sounds, extract them from a
decrypted CTR-N-TCUE v0 CIA:

```sh
python3 aux/ctr/menu_audio.py input.cia build/menu-audio
meson configure build/meson -Dmenu_audio=$PWD/build/menu-audio
```

In the desktop app, choose the folder under **Custom assets...**.

## Checking against the Lua reference

```sh
meson compile -C build/meson native-host game-cart
build/meson/native-host runtime build/meson/game.p8 300 > build/native.csv
python3 tests/reference/transpile.py build/meson/game.p8 build/game.reference.p8
luajit -joff tests/replay.lua build/game.reference.p8 300 > build/reference.csv
diff -u build/reference.csv build/native.csv
```

Both play 300 ticks with the same seed and inputs, and record checksums of RAM,
screen and palette. The reference uses doubles instead of 16.16 fixed point and
has no audio, so small rounding differences are expected, as are differences in
carts that read the audio state.

## Checking audio against PICO-8

The normal tests only check that audio renders. For a full comparison you need
PICO-8 0.2.7 on Linux and NumPy:

```sh
meson compile -C build/meson audio-render
python3 tests/conformance/suite.py --pico8 /path/to/pico8
```

Without a display, prefix the second command with `xvfb-run -a`. After a mixer
change, rebuild `audio-render` and add `--reuse` instead of `--pico8` to keep the
recording. Results go to `build/conformance/`; `report.json` lists how closely
each sound matches.

## Restore points

While the game is running, a restore point is a copy of its memory and loads
instantly. After a relaunch, or if the copy did not fit in memory, the runtime
replays the recorded inputs from the saved random seed. It then compares RAM
with the saved frame before switching over.

- Carts that depend on the clock, CPU load or audio timing may not replay
  exactly.
- Recording stops after 2,097,152 ticks, about 19 hours at 30 fps.
- Points belong to the processed cart, so changing its code starts afresh.
