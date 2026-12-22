# Third-party components in P8VC Builder packages

P8VC Builder itself is licensed under the EUPL v1.2; see `LICENSE`
(`LICENSE.txt` on Windows).

Packaged builds (AppImage and the Windows portable folder) redistribute the
following components. License texts ship next to each component where its
upstream provides one; versions and hashes are pinned in `packaging/fetch.sh`.

| Component | Version | License | Where |
| --- | --- | --- | --- |
| Qt (Core, Gui, Widgets, Concurrent) | 6.2 (AppImage), Fedora MinGW (Windows) | LGPL-3.0, dynamically linked | `usr/lib` / beside the `.exe` |
| CPython | 3.13 | PSF-2.0 | `python/` |
| Pillow | 13.0.0 | MIT-CMU | `python/.../site-packages/PIL` |
| makerom (Project_CTR) | 0.19.0 | MIT | `resources/builder/runtime/tools/*/makerom-LICENSE.txt` |
| bannertool | 1.2.3 | MIT | `resources/builder/runtime/tools/*/bannertool-LICENSE.txt` |
| 3dsxtool (devkitPro 3dstools) | 1.3.1 | see upstream: <https://github.com/devkitPro/3dstools> | `resources/builder/runtime/tools/*/` |
| shrinko8 | vendored | MIT | `resources/compiler/shrinko8/LICENSE` |
| z8lua (in the ARM runtime and screen-capture) | vendored | MIT (Lua) / WTFPL2 (z8lua additions) | `vendor/z8lua` in the source tree |
| Nunito Sans | variable | OFL-1.1 | `resources/aux/cia/fonts/OFL.txt` |
| MinGW-w64 runtime (Windows only) | Fedora | ZPL / MIT-style; libgcc/libstdc++ under GPL with the GCC Runtime Library Exception | beside the `.exe` |

Qt's source is available from <https://download.qt.io/>; the Windows build
uses Fedora's `mingw64-qt6-qtbase` package, whose sources are available from
Fedora. Users may replace the bundled Qt libraries with compatible builds.
