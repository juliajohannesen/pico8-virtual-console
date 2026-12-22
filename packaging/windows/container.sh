#!/bin/sh
# Runs inside registry.fedoraproject.org/fedora:43; see packaging/windows/build.sh.
# /src is the read-only checkout, /cache holds verified inputs, /out receives
# P8VC_Builder-windows-x86_64.zip (a portable folder; no installer).
set -eu

dnf -y -q install \
    mingw64-gcc-c++ mingw64-qt6-qtbase mingw64-winpthreads-static qt6-qtbase-devel \
    meson ninja-build python3 git unzip zip findutils binutils > /dev/null
git config --global --add safe.directory '*'

sysroot=/usr/x86_64-w64-mingw32/sys-root/mingw
work=/work
name="P8VC Builder"
# Staged without spaces so the shell DLL walk below can split paths safely;
# the archive's top-level folder is renamed to "$name" when zipping.
dist=$work/stage
tools=$work/tools
rm -rf "$work"
mkdir -p "$dist" "$tools"

echo "== Qt application (MinGW cross build)"
meson setup "$work/app" /src \
    --cross-file /usr/share/mingw/toolchain-mingw64.meson \
    --cross-file /src/packaging/windows/mingw64-qt6.ini \
    -Dbuilder=enabled --buildtype=release -Db_ndebug=true > "$work/meson-setup.log" 2>&1 || {
    tail -30 "$work/meson-setup.log"
    exit 1
}
meson compile -C "$work/app" p8vc-builder > "$work/meson-compile.log" 2>&1 || {
    tail -30 "$work/meson-compile.log"
    exit 1
}
install -m755 "$work/app/builder/p8vc-builder.exe" "$dist/p8vc-builder.exe"
x86_64-w64-mingw32-strip "$dist/p8vc-builder.exe"

echo "== Host packaging tools"
python3 /src/packaging/windows/build_screen_capture.py "$work/app" "$tools/screen-capture.exe"
mkdir -p "$work/3dstools"
tar -xzf /cache/3dstools-1.3.1.tar.gz -C "$work/3dstools" --strip-components=1
x86_64-w64-mingw32-g++ -std=c++11 -O2 -w -static -s -o "$tools/3dsxtool.exe" \
    "$work/3dstools/src/3dsxtool.cpp" "$work/3dstools/src/romfs.cpp"
unzip -q -j /cache/makerom-v0.19.0-win_x86_64.zip makerom.exe -d "$tools"
install -m644 /src/builder/runtime/tools/linux-x86_64/makerom-LICENSE.txt "$tools/makerom-LICENSE.txt"
unzip -q -j /cache/bannertool-1.2.3-windows.zip \
    bannertool-1.2.3-windows/bannertool.exe bannertool-1.2.3-windows/LICENSE.txt -d "$tools"
mv "$tools/LICENSE.txt" "$tools/bannertool-LICENSE.txt"

echo "== Qt and MinGW runtime DLLs"
mkdir -p "$dist/platforms" "$dist/styles"
cp "$sysroot/lib/qt6/plugins/platforms/qwindows.dll" "$dist/platforms/"
# offscreen backs --build/--screenshot batch mode.
cp "$sysroot/lib/qt6/plugins/platforms/qoffscreen.dll" "$dist/platforms/"
cp "$sysroot/lib/qt6/plugins/styles/qmodernwindowsstyle.dll" "$dist/styles/"
# Copy every non-system DLL the executable and plugins import, transitively.
pending=$(find "$dist" -name '*.exe' -o -name '*.dll')
while [ -n "$pending" ]; do
    next=
    for binary in $pending; do
        for dll in $(x86_64-w64-mingw32-objdump -p "$binary" | sed -n 's/^\s*DLL Name: //p'); do
            [ -e "$dist/$dll" ] && continue
            if [ -e "$sysroot/bin/$dll" ]; then
                cp "$sysroot/bin/$dll" "$dist/$dll"
                next="$next $dist/$dll"
            fi
        done
    done
    pending=$next
done
for required in Qt6Core.dll Qt6Gui.dll Qt6Widgets.dll libstdc++-6.dll; do
    [ -e "$dist/$required" ] || { echo "windows: $required was not deployed" >&2; exit 1; }
done
find "$dist" -name '*.dll' -exec x86_64-w64-mingw32-strip --strip-unneeded {} +

echo "== Bundled Python with Pillow"
unzip -q /cache/python-3.13.17-embed-amd64.zip -d "$dist/python"
mkdir -p "$dist/python/Lib/site-packages"
unzip -q /cache/pillow-13.0.0-cp313-cp313-win_amd64.whl -d "$dist/python/Lib/site-packages"
# The embeddable distribution ignores PYTHONPATH; its ._pth file is the path.
printf 'python313.zip\n.\nLib\\site-packages\n' > "$dist/python/python313._pth"

echo "== Resources and notices"
python3 /src/packaging/stage_resources.py --dest "$dist/resources" --host windows-x86_64 --tools "$tools"
install -m644 /src/LICENSE "$dist/LICENSE.txt"
install -m644 /src/packaging/THIRD-PARTY.md "$dist/THIRD-PARTY.md"
mkdir -p "$dist/licenses/qt"
cp /usr/share/licenses/mingw64-qt6-qtbase/LGPL-3.0-only.txt /usr/share/licenses/mingw64-qt6-qtbase/GPL-3.0-only.txt \
    "$dist/licenses/qt/"
install -m644 /src/packaging/windows/README.txt "$dist/README.txt"

echo "== Archive"
rm -f /out/P8VC_Builder-windows-x86_64.zip
mkdir -p "$work/dist"
mv "$dist" "$work/dist/$name"
(cd "$work/dist" && zip -q -r -X /out/P8VC_Builder-windows-x86_64.zip "$name")
ls -l /out/P8VC_Builder-windows-x86_64.zip
