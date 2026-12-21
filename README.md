# PICO-8 Virtual Console for Nintendo 3DS

An unofficial project to run PICO-8 cartridges on Nintendo 3DS using
[LÖVE Potion](https://github.com/lovebrew/lovepotion). The goal is to turn
a `.p8` cartridge into a standalone title with its own HOME Menu icon and
save data.

## First milestone

Build a small installable `.cia` that loads `romfs:/game/main.lua` on
launch. The test app should display a counter, increment it when the player
presses A, and restore its value after a full exit and relaunch.

The project is at the planning stage. There is no runnable build yet.

## Roadmap

1. Verify RomFS loading and persistent storage on a 3DS.
2. Add a desktop test host, cartridge parser and PICO-8 Lua translator.
3. Implement the cartridge environment, memory, graphics, controls and audio.
4. Package games with a command-line builder, then add a cross-platform Qt GUI.
