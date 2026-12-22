P8VC Builder - Nintendo 3DS
===========================

Packages PICO-8 cartridges (.p8 text or PNG) as Nintendo 3DS CIA and 3DSX files.

Run p8vc-builder.exe. Nothing else needs to be installed: Python, Pillow,
the prebuilt 3DS runtime and the packaging tools (makerom, bannertool,
3dsxtool) are all inside this folder. Keep the folder together; the program
looks for the "python" and "resources" folders next to itself.

Interactive builds run in a private temporary folder; when a build finishes,
choose where to save each CIA/3DSX package. Selecting a cartridge fills the
Title, Developer, Internal title, Product code and Unique ID fields and shows its label or emblem as the
icon preview; batch builds use those autofilled values too.

Batch builds (below) export to the current folder unless --output-dir or
--build-dir is given.

Command line (batch) use, for example from PowerShell:

    .\p8vc-builder.exe --cart C:\carts\game.p8 --format both --build

Because this is a windowed program, cmd.exe does not wait for it; use
"start /wait p8vc-builder.exe ..." there.

P8VC Builder is licensed under the EUPL v1.2; see LICENSE.txt.
Third-party components and licenses: see THIRD-PARTY.md and the licenses folder.
