# PICO-8 Virtual Console for Nintendo 3DS

An unofficial project to run PICO-8 cartridges on Nintendo 3DS using
[LÖVE Potion](https://github.com/lovebrew/lovepotion). The goal is to turn
a `.p8` cartridge into a standalone title with its own HOME Menu icon and
save data.

## Build your own cartridge

After Meson setup, select a trusted text `.p8` cart. Paths can be absolute
or relative to the project root. Quote paths containing spaces.

```sh
meson configure build/meson -Dcart=carts/starfall.p8
meson compile -C build/meson game
```

The default selection is Starfall. Meson remembers your selection, so after
editing the cart just repeat the compile command. The separate demo targets
keep their own cartridges. Copy **only** `build/meson/p8vc-game.3dsx` via
FTPD to `sdmc:/3ds/p8vc-game/p8vc-game.3dsx` and launch **P8VC Game** from
HBL. The 3DSX embeds the translated cart and its original Lua source.

- **D-pad**, **B** and **A** map to directions, O and X. **START** exits.
- **Y** toggles a roughly one-second sample of simulated ticks and frame
  uploads per second, skipped draws, discarded elapsed time and mean times
  per update, draw, texture upload and presentation call. Presentation
  includes any blocking in `love.graphics.present`. The last row shows
  Lua memory and total audio underruns since startup.
- Translation errors appear in the build output with the source location.
  A cart load or execution error freezes the last frame and shows details
  on the bottom screen. Use **Up/Down** to scroll. Lua errors include the
  original source line and cart stack when available.

This target accepts text cartridges only. PNG cartridges, multi-file
`#include` projects and some PICO-8 APIs are still unsupported.

## Headless replay

Run `luajit -joff tests/replay.lua build/meson/game.p8 > build/baseline.csv`
after building a game. The replay uses seed 1 and scripted Celeste controls
for 300 ticks. It records Adler-32 checksums of logical RAM, packed screen
and display palette on tick 1 and every 30 ticks. Compare CSVs with `diff`.
Host CPU timings on stderr exclude hashing, hardware presentation and audio.
Run both versions with the same interpreter and translated cart.

## Standard library test on 3DS

After setup, run `meson compile -C build/meson stdlib` and copy
`build/meson/p8vc-stdlib.3dsx` to `sdmc:/3ds/p8vc-stdlib/p8vc-stdlib.3dsx`.
Launch **P8VC Stdlib** from HBL. Orrery uses a coroutine to move four
planets around the sun. **A** picks new colors. **B** restarts the cart
with the original colors and shows **RESTARTED** via `stat(6)`.
**START** exits. The 30 FPS label shows the cart's target rate.

The runtime provides table helpers and iterators, metatables, coroutines,
turn-based trigonometry, seeded random numbers, byte strings, splitting
and numeric conversions. `run()` rebuilds the environment and RAM.
`reset()` restores hardware and drawing registers. `stop()` freezes the
screen and shows its message on the bottom display.

- Random sequences are reproducible within this runtime and can differ
  from PICO-8. Arithmetic still uses Lua numbers.
- `stat()` reports the target frame rate, launch parameter, mixer state
  and host date/time where available. Memory and CPU are host estimates.
  Both audio query ranges read the mixer directly, ahead of queued sound.
- `printh()` writes to the host console only. Clipboard access, custom
  pause menus and manual `flip()` loops are pending.

## Audio conformance

With Lua 5.1 or LuaJIT and a native C++17 compiler, the regular Meson
tests generate a synthetic cart, pack it with the runtime's Lua loader
and render it through the production mixer. This smoke test checks playback
and duration without requiring PICO-8 or any game files.

For a full comparison, use a Linux desktop with PICO-8 0.2.7 and Python
with NumPy. If NumPy is missing, replace `python3` with
`uv run --no-project --with numpy python` in the commands below.
Use an absolute path to the PICO-8 executable. For a headless desktop,
prefix the capture command with `xvfb-run -a`.

```sh
meson compile -C build/meson audio-render
python3 tests/conformance/suite.py --pico8 /path/to/pico8
```

The capture uses a private home directory and SDL disk audio. It trims the
startup jingle using sync tones. After changing the mixer, rebuild the host
renderer and reuse the local reference with
`python3 tests/conformance/suite.py --reuse`. A changed probe cart requires
a fresh capture. All generated files stay under `build/conformance/` by
default, including `reference.wav`, `mixer.wav` and `report.json`.

The suite sweeps all 64 pitches for each built-in waveform, checks all
eight volume levels, exercises the eight effect settings at speeds 6 and
16, tests arpeggios with changing instruments and volumes at speeds 8
and 9, and plays a four-channel chord. Separate probes at speeds 1 and
9 cover wide slides, slides into silence and isolated pitch drops.
Vibrato probes repeat four pitches at speeds 1, 5 and 32 to check that
the modulation continues across notes. A held phaser note after a rest
checks the beat envelope across a pattern boundary in 48 short windows.
Filter probes cover NOIZ, BUZZ and both strengths of detune, echo and
dampening. Two custom instruments play the same melody with repeated
notes, octave jumps and effect 3. One uses a looping sequence and the
other uses a signed waveform. Silence and sync are checked directly.
For the other cases, the report records the waveform pitch, volume or
effect speed in `case`, the sample range, magnitude spectrogram cosine
similarity (1 is a match) and RMS level difference in dB after a single
gain calibration. For noise, longer notes allow the suite to average power
over time and compare RMS amplitudes across seven frequency bands. This
measures spectral balance independently of the random sample sequence.
Positive dB means our mixer is louder. The comparison
exits nonzero on timing, silence or group threshold failures. Limits track
the current baseline, including small differences at note transitions.
This test excludes NDSP, physical speakers and phase-sensitive comparisons.

## Audio test on 3DS

After setup, run `meson compile -C build/meson audio`. Copy
`build/meson/p8vc-audio.3dsx` to `sdmc:/3ds/p8vc-audio/p8vc-audio.3dsx`
and launch **P8VC Audio** from HBL. Signal Deck plays a four-note chime
at startup. Start with the volume low.

- **Left / Right** selects one of eight waveforms. **A** plays it.
- **B** fades a two-channel music loop in or out. Try **A** over the loop.
- **Down** silences the mixer. **START** exits.

The runtime uses libctru NDSP directly. If initialization fails, games
continue silently with a warning. Check that the console's DSP firmware
is available to homebrew, typically at `sdmc:/3ds/dspfirm.cdc`. Firmware
is not included. The host mixer and Azahar's silent fallback are tested.
A native worker refills the three 384-sample buffers on NDSP notifications.
It runs at higher priority than the Lua game loop on the application core,
so long frames can be interrupted to supply audio. The mixer lock covers
one buffer at a time and is released before handing samples to NDSP.

The first-pass mixer generates 22,050 Hz mono PCM from four voices.
It reads the cart's packed song and SFX data, including RAM edits.
`sfx()` supports offsets, lengths, looping and channel selection.
`music()` supports pattern flags, channel reservations and fades.
Pitch increments, waveform levels, organ harmonics, phaser detuning and
pitch bends were checked against isolated PICO-8 0.2.7 recordings.
Slides interpolate note numbers, while drops reduce frequency linearly.
Both advance in 183-sample ticks, as do volume fades. Vibrato follows
the position in the sound effect and repeats every 16 ticks, with
eight pitch adjustments lasting two ticks each. Pitched voices
crossfade briefly at bend transitions.
Instrument 6 combines filtered noise and broadband noise using a
pitch-dependent gain curve fitted to reference levels and autocorrelation.
The mixer reads SFX filters and per-channel hardware registers live.
The low and high nibbles each contain one bit per channel.

| Register | Low nibble | High nibble |
| --- | --- | --- |
| `0x5f40` | Half speed and pitch | Half pitch |
| `0x5f41` | Long echo | Short echo |
| `0x5f42` | Round toward zero | Round away from zero |
| `0x5f43` | Strong dampening | Light dampening |

Custom instruments 8–15 use SFX slots 0–7. A sequence transposes
relative to C-2 and follows its own speed and loop points. Effect 3
reverses the usual pitch-change retrigger rule for sequences. Waveform
slots use 64 signed samples and retain the normal pitch drop. The mixer
supports one level of custom playback. Combined filters, noise, BUZZ
and detuning remain approximations. Changing half speed during a music
pattern does not recalculate the current pattern boundary.

To compare by ear, build `carts/filters.p8` with the game target described
above. In Filter Deck, use **Left / Right** to select a sound, **A** to
play it, **B** for the dry version and **Down** to stop. The custom
instruments use a plain triangle for the dry comparison.

## Graphics test on 3DS

The graphics test has been verified on hardware and in Azahar.

Build with `meson compile -C build/meson graphics` after setup. Copy
`build/meson/p8vc-graphics.3dsx` to `sdmc:/3ds/p8vc-graphics/p8vc-graphics.3dsx`
and launch **P8VC Graphics** in HBL. Both this test and Starfall are
included in the default build.

- **A** switches between Violet Tide, a ringed planet over a lake, and a
  labeled chart of shapes, patterns, clipping and sprite scaling.
- **B** swaps the display palette while retaining the framebuffer.
- **START** exits.

The runtime supports `line`, `rect`, `rrect`, `circ`, `oval`, their applicable
filled variants, `sspr`, `camera`, `clip`, `pal`, `palt` and `fillp`. Lines and
curves use integer pixel rounding and may differ from PICO-8 at the edges.
Inverted shapes, fill patterns embedded in color arguments and `tline` are
not implemented.

## Play Starfall

After the Meson setup below, run `meson compile -C build/meson`. Copy
**only** `build/meson/p8vc-runtime.3dsx` via FTPD to
`sdmc:/3ds/p8vc-runtime/p8vc-runtime.3dsx` and launch **P8VC Starfall**
from the Homebrew Launcher. The icon, Lua runtime and translated cartridge
are embedded. For each test, exit the game, overwrite the same file and
relaunch it. The separate `lovepotion.3dsx` is the bare engine.

Catch eight stars. Listen for a chime on each catch and a victory fanfare.
Move left and right with the D-pad, hold A to boost,
press B to restart, and press START to quit. The top screen displays the
128×128 framebuffer at 240×240. The bottom screen shows the controls.

The Starfall 3DSX with the shared memory model and tile-based score bar
has been tested on physical 3DS hardware and in Azahar. Both earlier CIA demos also
ran on hardware and in Azahar. To build Starfall as a CIA explicitly,
run `meson compile -C build/meson runtime-cia`. Check for a conflicting
title ID (`000400000F8C7200`) before installing.

## Cartridge transpiler

Meson translates `carts/starfall.p8` into `build/meson/starfall.p8` before
packaging. Run `meson compile -C build/meson transpile` for just this step.
To translate another text cart independently, use separate input and output
paths with `python3 compiler/p8.py input.p8 output.p8`.

The compiler supports compound assignments (including indexed targets),
`!=`, binary and hexadecimal fractions, floor division (`\`), byte reads
(`@addr`), `//` comments and single-line `if` and `while` shorthand. It
preserves line numbers and copies other cart sections unchanged.

Bitwise operators work on signed 16.16 values. For example, `1 >> 1`
returns `0.5`. All binary operators below also support compound assignment.

| Operation | Operators | Functions |
| --- | --- | --- |
| AND, OR, XOR, NOT | `&`, `\|`, `^^`, `~` | `band`, `bor`, `bxor`, `bnot` |
| Left, arithmetic right, logical right shift | `<<`, `>>`, `>>>` | `shl`, `shr`, `lshr` |
| Rotate left and right | `<<>`, `>><` | `rotl`, `rotr` |

Single-line `?` calls the runtime's `print` function. Use `?"hello"` at the
cursor or `?"score "..score,4,8,7` at a specific position and color.
The runtime draws a small original ASCII font directly into screen memory.
Letter case shares one glyph set. Extended P8SCII, most text controls,
general fixed-point arithmetic and `#include` are still unsupported.

## Cartridge memory

The loader decodes `__gfx__`, `__map__`, `__gff__`, `__music__` and `__sfx__`
into cartridge ROM. It ignores `__label__`. Each cart starts with its own
64 KiB of RAM and can restore ROM data through `reload()` up to address
`0x42ff`. External carts and persistent saves are pending.

- `peek` and `poke` support consecutive bytes. The 2-byte variants use signed
  integers and the 4-byte variants use signed 16.16 values, both little-endian.
  The transpiler accepts `@addr`, `%addr` and `$addr` for these reads.
- `memcpy` supports overlapping ranges. `memset` fills a range with one byte.
- `mget`, `mset`, `map`, `fget` and `fset` use the same bytes as direct RAM
  access. By default, map rows 32–63 share the lower half of the sprite sheet.
  Starfall uses layer-filtered tiles for the score bar and reloads them on B.
- Registers `0x5f54–0x5f57` control the sprite, screen and map windows and map
  width. The pen, cursor, out-of-bounds reads and button repeat delays also
  use RAM. Other hardware registers are only partially emulated.

Each cart has a private environment. Only use trusted carts since there are
no CPU or memory limits.

Run `meson test -C build/meson --print-errorlogs` for automated tests.
Install Lua 5.1 or LuaJIT before setup to also execute translated code and
play through Starfall in the host tests. A host C++17 compiler enables
the mixer tests.

## Roadmap

1. Expand PICO-8 Lua dialect translation and cartridge compatibility.
2. Extend graphics, memory mapping, math and input compatibility.
3. Refine synthesis and add persistent cart data.
4. Package games with a command-line builder, then add a cross-platform Qt GUI.

## Build LÖVE Potion for 3DS

The build patches LÖVE Potion 3.0.2 to mount the embedded game for
installed titles, use the SD card for saves and allow exiting with audio
disabled. A native texture method uploads the indexed framebuffer.

On an Arch-based Toolbx container named `devkitpro` with the devkitPro
pacman repositories configured, install the build dependencies once:

```sh
toolbox run --container devkitpro sudo pacman -S --needed \
  git cmake ninja patch pkgconf tar curl libarchive python-pillow 3ds-dev 3ds-liblua51 3ds-curl 3ds-lz4 \
  3ds-physfs 3ds-libvorbisidec 3ds-libmodplug 3ds-box2d 3ds-libjpeg-turbo \
  3ds-libpng 3ds-zlib 3ds-libogg
```

Install Python 3.8+, Meson 0.60 or newer and Ninja on the host. From the repository
root, configure once and build the test 3DSX:

```sh
meson setup build/meson
meson compile -C build/meson
```

Meson runs the 3DS build in the `devkitpro` toolbox. The first build fetches
pinned LÖVE Potion and lua-https commits, then uses upstream CMake to
cross-compile the runtime. The sources and intermediate files stay in the
target's private build directory.

The underlying `lovepotion` target publishes three files:

- `build/meson/lovepotion.elf` is the linked ARM executable.
- `build/meson/lovepotion.3dsx` targets the Homebrew Launcher.
- `build/meson/lovepotion-assets.tar` contains the runtime RomFS and icon.

For subsequent builds, run `meson compile -C build/meson`. To refetch the sources and rebuild from scratch, run
`meson setup --wipe build/meson` before compiling.

## Build and test the counter CIA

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
