# z8lua (vendored PICO-8 branch)

Source: https://github.com/samhocevar/z8lua (branch `pico8`, commit 2024-11-14).

A fork of Lua 5.2.4 that implements PICO-8 syntax and fixed-point arithmetic.
The base Lua code is MIT licensed; the z8lua additions carry WTFPL2 headers
in the individual source files. See those headers for details.

The Meson build copies the C sources to C++ before compiling because
`fix32.h` uses C++ operators. The 3DS CMake build does the same with
`LANGUAGE CXX`.

Local changes from the vendored upstream snapshot:
- `lpico8lib.c`: clamp the sine lookup index at the quarter-turn boundary
  (fixes an out-of-bounds read at `sin(0.25)`/`cos(0.5)`).
- `lpico8lib.c`: cast `tostr` integer formatting arguments to match printf
  formats on platforms such as ARM newlib where `uint32_t` is `unsigned long`.
- `fix32.h`: add `int`/`unsigned int` constructors and casts when those differ
  from `int32_t`/`uint32_t`, fixing overload ambiguity and integer conversions on
  ARM.
