# shrinko8 cartridge preprocessing (vendored subset)

Source: https://github.com/thisismypassport/shrinko8 (MIT License, see `LICENSE`).

This subset contains the Python modules used by `compiler/p8.py` to read,
preprocess (including `#include` resolution), and write PICO-8 text carts
while preserving the PICO-8 Lua dialect and source line numbers. Minification
and renaming are intentionally not enabled during the build.
