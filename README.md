# PICO-8 Virtual Console for Nintendo 3DS

An unofficial C++17 runtime that executes PICO-8 cartridges with the
vendored z8lua PICO-8 interpreter (16.16 fixed-point arithmetic and native
PICO-8 dialect support). The 3DS frontend uses libctru, Citro2D/Citro3D
and NDSP. A headless executable runs the same code for regression tests.
Cartridges are preprocessed at build time with vendored shrinko8.

## Desktop packages without a 3DS toolchain

The Qt builder uses a bundled prebuilt ARM runtime by default. Cartridge builds
do not invoke Meson, Ninja, Toolbx, CMake, devkitARM, or a network downloader.
The standalone Python driver can also be used directly:

```sh
python3 -B builder/standalone/build.py \
  --cart carts/stdlib.p8 --build-dir build/standalone \
  --formats cia 3dsx --title Stdlib
```

A source checkout needs Python and Pillow; a packaged Windows application uses
its bundled Python environment. See `builder/standalone/README.md` for the
bundle layout, tool provenance, and maintainer-only runtime refresh commands.

When a cartridge is selected in the builder window, its first two Lua comment
lines (or the `__meta:title__` block) fill the Title, Developer and Internal
title fields, and its `__label__` art or Starfall emblem appears as the icon
preview. Hand-edited fields stay put; choosing a different cartridge with
Browse starts a fresh autofill. Batch mode (`--build`) and `--screenshot`
use the same autofilled values. The read-only probe lives in
`builder/standalone/cart_info.py`; the remaining sections describe
full-source and maintainer builds.

## Setup

On the host, install Meson 0.60+, Ninja, Python 3.8+, C and C++17 compilers
and pkg-config. z8lua and shrinko8 are bundled, so no host Lua development
package is needed. A LuaJIT or Lua 5.1 executable enables the additional
double-precision reference tests.

The 3DS build runs in a Toolbx container named `devkitpro`. With devkitPro's
pacman repositories configured in an Arch-based container, install the
toolchain and packaging utilities once.

```sh
toolbox run --container devkitpro sudo pacman -S --needed \
  cmake ninja pkgconf curl libarchive python-pillow 3ds-dev
meson setup build/meson
meson compile -C build/meson
meson test -C build/meson --print-errorlogs
```

The default build creates demo 3DSX files. The host tests can run without
the toolbox by omitting the compile step.

## Build your own cartridge

After Meson setup, select a trusted `.p8` or PNG cartridge (`.p8.png` or a
160×205 `.png`). Paths can be absolute or relative to the project root. Quote
paths containing spaces.

```sh
meson configure build/meson -Dcart=carts/starfall.p8
meson compile -C build/meson game
```

The default selection is Starfall. Meson remembers your selection, so after
editing the cart just repeat the compile command. The separate demo targets
keep their own cartridges. Copy **only** `build/meson/p8vc-game.3dsx` via
FTPD to `sdmc:/3ds/p8vc-game/p8vc-game.3dsx` and launch **P8VC Game** from
HBL. The 3DSX embeds the processed cart and its original Lua source.

- **D-pad** or **Circle Pad** controls direction. Tilting the Circle Pad
  diagonally presses two directions together. **B** and **A** map to O and X.
  **START** exits 3DSX builds; close an installed CIA from the HOME Menu.
- Tap the **Touch Screen** to pause gameplay and audio. Choose **Resume Game**
  to continue or **Reset** to restart after confirmation. Use **Create Restore Point**
  to save the current frame and **Load Restore Point** to return to it. In 3DSX builds, **START** exits even while paused.
- Use **Up/Down** on the D-pad or Circle Pad to select an available action.
  Press **Right** to select the dated preview. In confirmation dialogs,
  **A** means Yes and **B** means No. After saving or loading, press **A**
  to return to the pause menu. **B** resumes gameplay from the pause menu. Gameplay
  and cartridge audio stay paused until the 200 ms exit fade finishes.
- Optional menu sounds use `-Dmenu_audio=directory`. Run
  `python3 aux/ctr/menu_audio.py input.cia build/menu-audio` with a decrypted
  CTR-N-TCUE v0 CIA to render the five local audio files. The renderer
  approximates the bank's envelopes and mixes to 32 kHz mono. The default
  build needs no CIA and includes no menu sounds.
- Menu artwork defaults to the bundled LA4 BCLIM files in `runtime/icons/`:
  `icon_resume_00.bclim` (32×32), `icon_reset_00.bclim` and
  `icon_save_00.bclim` (64×64). Override the set with `-Dmenu_icons=directory`
  or `--menu-icons DIRECTORY` for the standalone builder; a custom directory
  must contain all three files.
- **Y** toggles the timing overlay. Compare simulated ticks per second
  with the target rate. Uploads count distinct frames sent to the GPU.
  The display reports mean update, draw, texture upload and GPU frame wait
  times, discarded elapsed time, Lua memory and cumulative audio underruns.
- Cartridge processing errors appear in the build output. A cart load or
  execution error freezes the last frame and shows details on the bottom
  screen. Use **Up/Down** to scroll. Lua errors include the
  original source line and cart stack when available.

This target accepts text `.p8` cartridges and PNG cartridges (`.p8.png` or a
160×205 `.png`); some PICO-8 APIs are still unsupported. Text carts may use
shrinko8 `#include` directives; included Lua and cartridge sections are
resolved at build time. PNG cartridges keep their cartridge label for HOME
Menu artwork, and text carts may include a `__label__` section.

## Restore points

The 3DS saves one point per processed cartridge in `sdmc:/3ds/p8vc/`.
The 3DSX and CIA share the same point when the processed code and ROM
match. Creating a new point replaces the old one after confirmation. Reset
leaves it intact. The preview shows the saved screen and palette.

During play, the runtime keeps a memory checkpoint of Lua, RAM, drawing
state, input, random numbers and the mixer. Loading it does not replay
earlier frames. After relaunch, or if the checkpoint could not fit in
memory, the runtime rebuilds the game from the saved seed and input history.
The SD file contains no live pointers. This recovery takes longer for longer
sessions. Press **B** to cancel and keep the current game.

Recovery checks the file and compares the reconstructed RAM with the saved
frame before switching games. RAM equality cannot verify hidden Lua state.
Carts that depend on the real clock, CPU load or asynchronous audio timing
may diverge. Recording is limited to 2,097,152 ticks per run (about 19 hours
at 30 Hz or 9.7 hours at 60 Hz). Reaching that limit disables new saves
until reset or load and keeps the existing point.

## CIA packaging

Use `meson compile -C build/meson cia` for the selected game or
`meson compile -C build/meson runtime-cia` for Starfall. The build downloads
verified Linux x86-64 releases of makerom 0.19.0 and bannertool 1.2.3.
The HOME Menu icon and banner show a cartridge with the cart's
`__label__` art, and the banner plays the PICO-8 startup chime. Starfall
uses its star and ship sprites. Other carts without artwork use the P8 mark.
The banner uses the first line of
`__meta:title__` or the leading Lua title comment, falling back to the
package name. The default SMDH names remain **P8VC Game** and
**P8VC Starfall**, both published by **P8VC**.

| Output | Title ID |
| --- | --- |
| `p8vc-game.cia` | `000400000F8C7300` |
| `p8vc-runtime.cia` | `000400000F8C7200` |

These are the Meson defaults. The desktop builder instead generates both IDs
from the cartridge: the unique ID is a hash of its name and author, and the
product code is the first four letters of its name. Rebuilding a game keeps its
ID, so installing it updates the old copy. Untitled carts use their file name.
Generated unique IDs span 0xF8000 to 0xFEFFF (28,672 values), so two games can
in rare cases collide; edit the Unique ID field if they do. With the Meson
defaults, all games share one ID and installing another replaces the previous
one. The original counter demo used a different ID.

### Preview the HOME Menu artwork

Run `meson compile -C build/meson game-presentation runtime-presentation`
to render both previews without compiling the runtime or downloading CIA
tools. Each prefix (`game` or `runtime`) produces a 48×48 `-icon.png`, a
256×128 `-banner.png` and a `-title.json` in the build directory. The CIA
targets consume these same files. To set both the selected game's SMDH
name and banner title, use `meson configure build/meson -Dcia_title="My Game"`.
Clear the override with `-Dcia_title=`. This leaves the 3DSX and Starfall
runtime package unchanged.

For a standalone preview, pass a text cart and output prefix. This
example writes `build/preview/demo-icon.png`, `demo-banner.png` and
`demo-title.json`.

```sh
toolbox run --container devkitpro python -B aux/cia/presentation.py \
  carts/starfall.p8 build/preview/demo --profile runtime
toolbox run --container devkitpro python -B tests/cia_presentation.py
```

With Pillow installed locally, `python3` also works. The CLI and Python
`generate(cart_path, output, **options)` function support `game` (default)
and `runtime` profiles. Use `--title` for both titles, `--display-title`
for just the artwork and `--publisher` for the SMDH publisher. The JSON
contains `short_title`, `long_title`, `publisher` and `display_title`.
The pixel font renders up to two lines of uppercase ASCII, abbreviating
long titles and replacing unsupported glyphs. Use a short ASCII display
title for non-Latin names. SMDH text keeps Unicode within the field limits.

## Runtime layout

- `source/core` owns the cart, interpreter, scheduler and per-cart state.
- `source/modules` implements memory, graphics, text, audio, math and
  controls. Files named `wrap_*.cpp` expose operations to Lua.
- `vendor/z8lua` contains the PICO-8 Lua fork compiled as C++.
- `compiler/shrinko8` and `compiler/p8.py` preprocess text and PNG carts and
  resolve `#include` directives in text carts without minifying or rewriting
  the Lua dialect.
- `runtime` contains trusted Lua helpers for table and string operations,
  coroutines, lifecycle control and source diagnostics.
- `platform/ctr` handles RomFS, input polling, display and the NDSP worker.
  Each simulated tick runs update and draw. Catch-up presents only the last
  frame and caps the backlog at 100 ms.
- `platform/host` replays deterministic inputs. `tests/reference` holds
  the earlier Lua implementation for comparison; its transpiler is
  test-only. It stays out of RomFS.

## Headless replay

```sh
meson compile -C build/meson native-host game-cart
build/meson/native-host runtime build/meson/game.p8 300 > build/native.csv
python3 tests/reference/transpile.py build/meson/game.p8 build/game.reference.p8
luajit -joff tests/replay.lua build/game.reference.p8 300 > build/reference.csv
diff -u build/reference.csv build/native.csv
```

Both runners use seed 1 and scripted input for 300 ticks. Each records
Adler-32 checksums of logical RAM, packed screen and display palette on
tick 1 and every 30 ticks. The native runner advances a silent mixer.
The Lua reference omits audio and can differ on games that query its
state. The native runner uses z8lua 16.16 fixed-point arithmetic while the
optional Lua reference uses doubles, so results may differ at rounding
edges. Native timing on stderr excludes hashing and display. Use the
hardware overlay to evaluate actual frame pacing.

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
  from PICO-8. Arithmetic uses z8lua's PICO-8 16.16 fixed-point numbers,
  built-in trig, bitwise operations and string byte indexing.
- `stat()` reports the target frame rate, launch parameter, mixer state
  and host date/time where available. Memory and CPU are host estimates.
  Both audio query ranges read the mixer directly, ahead of queued sound.
- `printh()` writes to the host console only. Clipboard access, custom
  pause menus and manual `flip()` loops are pending.

## Audio conformance

The regular Meson tests generate a synthetic cart, decode it with the
native cartridge loader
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

To compare by ear, run `meson compile -C build/meson filters` and launch
`p8vc-filters.3dsx`. In Filter Deck, use **Left / Right** to select a sound, **A** to
play it, **B** for the dry version and **Down** to stop. The custom
instruments use a plain triangle for the dry comparison.

## Graphics test on 3DS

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

After setup, run `meson compile -C build/meson`. Copy
**only** `build/meson/p8vc-runtime.3dsx` via FTPD to
`sdmc:/3ds/p8vc-runtime/p8vc-runtime.3dsx` and launch **P8VC Starfall**
from the Homebrew Launcher. The icon, native runtime and processed cartridge
are embedded. For each test, exit the game, overwrite the same file and
relaunch it.

Catch eight stars. Listen for a chime on each catch and a victory fanfare.
Move left and right with the D-pad or Circle Pad, hold A to boost,
press B to restart, and press START to quit. The top screen displays the
128×128 framebuffer at 240×240. The bottom screen shows the touch menu prompt.

## Cartridge preprocessing

Meson runs `compiler/p8.py` on each demo cartridge before packaging; for
Starfall, `meson compile -C build/meson runtime-cart` runs just the
preprocessing step and writes `build/meson/starfall.p8`. To process another
cartridge independently, use separate input and output paths with
`python3 compiler/p8.py input.p8 output.p8` (or pass a `.p8.png`/`.png` PNG
cartridge). `#include` paths in text carts are resolved relative to the
including cart by shrinko8, supporting included `.lua` files and the Lua code
of included `.p8` carts. The output keeps PICO-8
syntax so z8lua executes it
directly; line numbers are preserved and a matching debug source is written
for runtime diagnostics.

The PICO-8 dialect supports compound assignments (including indexed
targets), `!=`, fixed-point binary and hexadecimal fractions, floor division
(`\`), byte reads (`@addr`), `//` comments, single-line `if`/`while` and `?`
print shorthand. Use `?"hello"` at the cursor or
`?"score "..score,4,8,7` at a specific position and color.

Fixed-point operators work on signed 16.16 values. For example, `1 >> 1`
returns `0.5`. All binary operators below also support compound assignment.

Button and pattern symbols such as `❎` and `▒` are single characters and hold
the same values as in PICO-8. The console has one controller, so `btn` and
`btnp` always report players 1–7 as idle.

| Operation | Operators | Functions |
| --- | --- | --- |
| AND, OR, XOR, NOT | `&`, `\|`, `^^`, `~` | `band`, `bor`, `bxor`, `bnot` |
| Left, arithmetic right, logical right shift | `<<`, `>>`, `>>>` | `shl`, `shr`, `lshr` |
| Rotate left and right | `<<>`, `>><` | `rotl`, `rotr` |

The runtime draws a small original ASCII font directly into screen memory.
Letter case shares one glyph set. Symbols and kana come from the PICO-8 font,
which is CC-0. `print` supports the P8SCII control codes: colours, cursor
movement, sizes, outlines, decoration, delays, inline characters, memory
writes and sound, as well as custom fonts at `0x5600` and default attributes
at `0x5f58`.

## Cartridge memory

The loader decodes `__gfx__`, `__map__`, `__gff__`, `__music__` and `__sfx__`
into cartridge ROM. It ignores `__label__`. Each cart starts with its own
64 KiB of RAM and can restore ROM data through `reload()` up to address
`0x42ff`. Cartridge ROM is read-only.

`cartdata(id)` opens 64 persistent numbers for `dget` and `dset`, also mapped
to `0x5e00`. The 3DS stores them in `sdmc:/3ds/p8vc/<id>.p8d`, shared by every
cart that uses the same id. Loading a restore point also restores this data.

`tline` draws textured lines from the map, with looping, layers and adjustable
precision. Filled shapes can be inverted, and colours can carry fill patterns,
through register `0x5f34`.

`flip()` ends the frame wherever it is called, so carts may use their own main
loop instead of `_update` and `_draw`.

`extcmd` supports `pause` (opens the Virtual Console menu), `reset` and
`shutdown`; the desktop-only commands are ignored.

These functions are accepted but do nothing, so carts that use them still run:
`menuitem`, `cstore`, `load`, `serial`, and `reload` from another cart.

- `peek` and `poke` support consecutive bytes. The 2-byte variants use signed
  integers and the 4-byte variants use signed 16.16 values, both little-endian.
  The PICO-8 dialect accepts `@addr`, `%addr` and `$addr` for these reads.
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
Install Lua 5.1 or LuaJIT before setup to also run the double-precision Lua
reference tests; the C++ runtime tests execute processed carts with z8lua.
A host C++17 compiler enables the mixer tests.

## Roadmap

1. Expand PICO-8 Lua dialect and cartridge compatibility.
2. Extend graphics, memory mapping, math and input compatibility.
3. Refine synthesis and add persistent cart data.
4. Add per-game title IDs, then a cross-platform Qt builder.
