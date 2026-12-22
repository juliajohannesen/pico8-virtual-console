# 📺 PICO-8 Virtual Console

Turn PICO-8 carts into virtual console titles you can install on a modded
Nintendo 3DS.

![Celeste on the 3DS HOME Menu, with a Virtual Console banner][home-menu]

## Package a Game

1. Get P8VC Builder from [Releases][releases].
   - **Windows:** unzip it and run `p8vc-builder.exe`.
   - **Linux:** make the AppImage executable and run it. It needs glibc 2.35 or
     newer (Ubuntu 22.04 or later).
2. Click **Browse...** and pick a cart. The title, developer, icon and IDs are
   filled in from it; change whatever you like.
3. Click **Build**, then choose where to save the file.
4. Install the CIA with a title manager such as FBI, or copy the 3DSX into
   `/3ds/` on the SD card.

There's a command line too:

```sh
./P8VC_Builder-x86_64.AppImage --cart game.p8 --format both --build
```

## Controls

| 3DS                 | In Game                              |
| ------------------- | ------------------------------------ |
| D-pad or Circle Pad | Directional buttons                  |
| B                   | O button                             |
| A                   | X button                             |
| Touch screen        | Virtual Console menu                 |
| Y                   | Super-secret performance stats (WIP) |
| START               | Exit (3DSX only)                     |

The virtual console menu can:

- Save a restore point.

- Load a restore point.

- Reset the game.

Restore points and cart saves are kept in `/3ds/p8vc/` on the SD card.

## What Works

Most of the PICO-8 API! Graphics, sound and music are well tested, `cartdata`,
`flip` loops and P8SCII text as well.

## What Doesn't

Some features are deliberately omitted:

- `menuitem`, `cstore`, `load` and `serial` do nothing. Carts that call them
  still run.
- `reload` can't read from another cart.
- Beta mouse controls are not supported, though it may be added in the future,
  with the lower screen or c-stick.
- Only one player is supported.
- Some audio filters and hardware registers are approximations.

## Building from source

See [docs/development.md][development] for the runtime and tests, and
[packaging/README.md][packaging] for the desktop packages and
releases.

## Credits

Built on [z8lua][z8lua],
[shrinko8][shrinko8],
[DevKitPro][devkitpro],
[makerom][makerom] and
[bannertool][bannertool]. Licenses are listed
in [THIRD-PARTY.md][third-party].

This is an unofficial project, not affiliated with Lexaloffle or Nintendo.
[PICO-8][pico8] is developed by Lexaloffle.

## License

Licensed under the [EUPL v1.2][license]. Third-party components keep their own
licenses.

### What the License Doesn't Cover

The EUPL only applies to this project's own work. The repository and the games
it packages also include material that belongs to others:

- **Nintendo:** the Virtual Console icon border, banner models and menu icons.
- **Lexaloffle:** the PICO-8 startup chime and logo.

These remain the property of their owners, and this project's license gives you
no rights to them.

[home-menu]: docs/home-menu.png
[releases]: https://github.com/juliajohannesen/pico8-virtual-console/releases
[development]: docs/development.md
[packaging]: packaging/README.md
[z8lua]: https://github.com/samhocevar/z8lua
[shrinko8]: https://github.com/thisismypassport/shrinko8
[devkitpro]: https://devkitpro.org
[makerom]: https://github.com/3DSGuy/Project_CTR
[bannertool]: https://github.com/carstene1ns/3ds-bannertool
[third-party]: packaging/THIRD-PARTY.md
[license]: LICENSE
[pico8]: https://www.lexaloffle.com/pico-8.php
