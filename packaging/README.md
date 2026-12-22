# Release packaging

Two self-contained desktop packages of the Qt builder. Neither needs Python,
Pillow, Qt, Meson, Toolbx or devkitPro on the user's machine; both run the
standalone engine (`builder/standalone/build.py`) with a bundled Python.

```sh
packaging/appimage/build.sh          # build/dist/P8VC_Builder-x86_64.AppImage
packaging/windows/build.sh --test    # build/dist/P8VC_Builder-windows-x86_64.zip (+ Wine smoke test)
```

Both scripts run in containers (Podman, or Docker via `CONTAINER_ENGINE=docker`)
and need network access only for the container's distribution packages.
Every third-party input is downloaded by `packaging/fetch.sh` into
`build/packaging-cache` and verified against a pinned SHA-256 first.

## What each package contains

| | AppImage (Linux x86-64) | Windows portable zip (x86-64) |
| --- | --- | --- |
| Build base | Ubuntu 22.04 container; **glibc ≥ 2.35** on the user's machine | Fedora 43 MinGW cross build |
| Qt | 6.2 via linuxdeploy-plugin-qt (xcb + offscreen) | 6.10 DLLs beside the `.exe` (windows + offscreen, modern Windows style) |
| Python | python-build-standalone CPython 3.13 + Pillow 13 | python.org embeddable CPython 3.13 + Pillow 13 |
| makerom | 0.19.0 built from source (release binary needs glibc 2.38) | 0.19.0 official Windows release |
| bannertool | 1.2.3 built from source | 1.2.3 official Windows release |
| 3dsxtool | checked-in devkitPro binary (glibc 2.14) | 3dstools 1.3.1 built from source with MinGW |
| screen-capture | built from this tree | built from this tree with MinGW |

The app detects the bundle at startup (`builder/main.cpp`):

```text
Windows:  p8vc-builder.exe, python/python.exe, resources/...
AppImage: usr/bin/p8vc-builder, usr/lib/p8vc-builder/{python/bin/python3,resources/...}
```

`resources/` is staged by `stage_resources.py` from Git-tracked files only and
mirrors the checkout layout `build.py` expects. When a bundle is found,
relative command-line paths resolve against the current directory; interactive
builds use a private temporary folder and prompt for where to save each package,
while `--build` exports to the current directory unless `--output-dir` or
`--build-dir` is given.

## Verification

`verify_package.py` applies the standalone integration test's structural CIA and
3DSX checks (NCCH identity, SMDH title, official VC icon frame, VC CGFX slots,
startup CWAV) to a package's exported files. `appimage/container.sh` runs a real
batch build from the AppDir before packing; `windows/build.sh --test` runs one
under Wine and also captures the real GUI under Xvfb. The smoke cart
`carts/stdlib.p8` has the title line `-- Orrery`, so batch autofill exports
`Orrery.cia` and `Orrery.3dsx`.

Expected, harmless differences from a source-checkout build:

- The VC plaque text is rasterized by the bundled Pillow's FreeType, so its edge
  antialiasing can differ by a few hundred pixels from a host Pillow.
- Windows `3dsxtool` stores RomFS files in alphabetical order; file contents are
  identical and the runtime opens them by name.

## Known limitations

- Windows `--screenshot` (offscreen platform) renders no text: offscreen Qt
  uses fontconfig, which has no fonts configured on Windows. The real window and
  `--build` batch mode are unaffected.
- On Windows, cancelling a build terminates Python but not an already-running
  makerom/bannertool child, which finishes on its own; output is still not
  exported.
- The Windows build is a GUI-subsystem program: from `cmd.exe` use
  `start /wait p8vc-builder.exe --build ...` to wait for batch mode.
- Neither package is code-signed.
