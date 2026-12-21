# P8VC Builder prototype

Run from the repository root. Only the prototype needs PySide6 Essentials.
Use the host and devkitPro Toolbx setup from the project README for real builds.

```sh
uv run --no-project --with 'PySide6-Essentials>=6.8' python builder/prototype/builder.py
```

With PySide6 installed, use these commands to inspect the window or run the same
form offscreen. The second command runs a real build and returns nonzero on failure.

```sh
python builder/prototype/builder.py --screenshot /tmp/p8vc.png
python builder/prototype/builder.py --build --cart carts/stdlib.p8 --format both --build-dir build/rom-test
```

Relative form paths start at the repository root. Pick a dedicated build folder
visible inside Toolbx. Reusing it reconfigures the selected game and replaces
its packages. Use a new empty folder if the first setup was interrupted.
Installing another CIA with the same unique ID replaces that title on the 3DS.

## C++ handoff

- Use a resizable 680 × 515 QMainWindow with the Windows QStyle when available,
  system palette and fonts. Keep Files above the Game information and Package
  forms. Put the buttons beneath them, then a stretching read-only QPlainTextEdit,
  a QProgressBar and a QStatusBar with elapsed time.
- Ctrl+O browses for a text cart. F5 builds, Esc cancels, Ctrl+Shift+O opens the
  build folder, Ctrl+S saves the log and Ctrl+L clears it. Disable input during
  builds. The title follows the filename until manually edited.
- Map the form to BuildProfile in SelectedCart mode. Replace the prototype's
  QProcess calls with BuildController signals and cancel(). Run synchronous
  preflight off the UI thread. The controller also requires an outputDir for
  ArtifactExporter. Choose a separate export folder and handle overwrite/retry.
  The prototype opens Meson's build folder and reports the original packages.
- Custom assets accepts a CIA icon PNG and optional menu icon/audio directories.
  Its experimental VC checkbox (`--vc-banner`) maps to Meson's `vc_candidate`.
  Add this option to BuildProfile and MesonDriver when porting. Do not change
  the CIA renderer or its existing metadata behavior during the UI port.
- The Python bridge uses a POSIX process group for cancellation. Verify cancellation
  during Toolbx jobs on the target platform. The offscreen check cannot confirm
  that the desktop file manager launches or that a CIA runs on hardware.

```sh
meson setup build/host-check -Dbuilder=enabled
meson test -C build/host-check --print-errorlogs builder-models builder-process cia-presentation
```
