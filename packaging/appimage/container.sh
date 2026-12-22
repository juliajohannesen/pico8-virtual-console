#!/bin/sh
# Runs inside docker.io/library/ubuntu:22.04; see packaging/appimage/build.sh.
# /src is the read-only checkout, /cache holds verified inputs, /out receives
# the AppImage.
set -eu

export DEBIAN_FRONTEND=noninteractive
# Rootless containers without subordinate IDs cannot drop to the _apt user.
echo 'APT::Sandbox::User "root";' > /etc/apt/apt.conf.d/00p8vc-sandbox
apt-get update -qq
apt-get install -y -qq --no-install-recommends \
    build-essential ca-certificates cmake file git meson ninja-build pkg-config \
    python3 qmake6 qt6-base-dev qt6-base-dev-tools libgl-dev libfontconfig1 libxkbcommon0 \
    > /dev/null
git config --global --add safe.directory '*'

work=/work
appdir=$work/AppDir
bundle=$appdir/usr/lib/p8vc-builder
tools=$work/tools
rm -rf "$work"
mkdir -p "$work" "$tools"

echo "== Qt application and screen-capture helper"
# Meson 0.61 only probes qmake-Qt6/qmake; linuxdeploy-plugin-qt reads it too.
export QMAKE=/usr/lib/qt6/bin/qmake
# It also misses moc/uic/rcc in Qt's libexec directory; expose them as *-qt6.
mkdir -p "$work/qt6-tools"
for tool in moc uic rcc; do
    ln -sf /usr/lib/qt6/libexec/$tool "$work/qt6-tools/$tool-qt6"
done
export PATH="$work/qt6-tools:$PATH"
meson setup "$work/app" /src -Dbuilder=enabled --buildtype=release -Db_ndebug=true > "$work/meson-setup.log" 2>&1 || {
    tail -30 "$work/meson-setup.log"
    exit 1
}
meson compile -C "$work/app" p8vc-builder screen-capture

echo "== makerom 0.19.0 (from source, for the glibc 2.35 floor)"
mkdir -p "$work/ctr"
tar -xzf /cache/Project_CTR-makerom-v0.19.0.tar.gz -C "$work/ctr" --strip-components=1
make -s -C "$work/ctr/makerom" deps > /dev/null
make -s -C "$work/ctr/makerom" program > /dev/null
install -m755 "$work/ctr/makerom/bin/makerom" "$tools/makerom"
install -m644 "$work/ctr/makerom/LICENSE" "$tools/makerom-LICENSE.txt"

echo "== bannertool 1.2.3 (from source)"
mkdir -p "$work/bannertool"
tar -xzf /cache/bannertool-1.2.3-src.tar.gz -C "$work/bannertool" --strip-components=1
# Upstream only states 3.28 because that is Ubuntu 24.04's CMake.
sed -i 's/cmake_minimum_required(VERSION 3.28)/cmake_minimum_required(VERSION 3.22)/' \
    "$work/bannertool/CMakeLists.txt"
cmake -S "$work/bannertool" -B "$work/bannertool/build" -DCMAKE_BUILD_TYPE=Release > /dev/null
cmake --build "$work/bannertool/build" -j"$(nproc)" > /dev/null
install -m755 "$(find "$work/bannertool/build" -maxdepth 2 -type f -name bannertool -perm -u+x | head -n1)" \
    "$tools/bannertool"
install -m644 "$work/bannertool/LICENSE.txt" "$tools/bannertool-LICENSE.txt"

echo "== 3dsxtool and screen-capture"
# The checked-in devkitPro 3dsxtool only needs glibc 2.14.
install -m755 /src/builder/runtime/tools/linux-x86_64/3dsxtool "$tools/3dsxtool"
install -m755 "$work/app/screen-capture" "$tools/screen-capture"
strip "$tools/makerom" "$tools/bannertool" "$tools/screen-capture"

echo "== Qt deployment"
install -Dm755 "$work/app/builder/p8vc-builder" "$appdir/usr/bin/p8vc-builder"
install -Dm644 /src/packaging/appimage/p8vc-builder.desktop "$appdir/usr/share/applications/p8vc-builder.desktop"
for size in 16 24 32 48 64 128 256; do
    install -Dm644 "/src/builder/icons/p8vc-builder-$size.png" \
        "$appdir/usr/share/icons/hicolor/${size}x$size/apps/p8vc-builder.png"
done
cp /cache/linuxdeploy-x86_64.AppImage /cache/linuxdeploy-plugin-qt-x86_64.AppImage /cache/appimagetool-x86_64.AppImage "$work/"
chmod +x "$work"/*.AppImage
export APPIMAGE_EXTRACT_AND_RUN=1
# offscreen backs --build/--screenshot batch mode; xcb covers X11 and XWayland.
export EXTRA_PLATFORM_PLUGINS=libqoffscreen.so
(cd "$work" && ./linuxdeploy-x86_64.AppImage --appdir "$appdir" \
    --executable "$appdir/usr/bin/p8vc-builder" \
    --desktop-file "$appdir/usr/share/applications/p8vc-builder.desktop" \
    --icon-file "$appdir/usr/share/icons/hicolor/256x256/apps/p8vc-builder.png" \
    --plugin qt > "$work/linuxdeploy.log")
# linuxdeploy links the AppImage's own icon to an arbitrary size.
ln -sf usr/share/icons/hicolor/256x256/apps/p8vc-builder.png "$appdir/p8vc-builder.png"

# Python and resources are added after linuxdeploy so it does not rewrite the
# RPATHs of CPython's or Pillow's own bundled libraries.
echo "== Bundled Python with Pillow"
mkdir -p "$bundle"
tar -xzf /cache/cpython-3.13.18-linux-x86_64.tar.gz -C "$bundle"
python=$bundle/python/bin/python3
"$python" -I -m pip install -q --no-index --no-compile --no-warn-script-location \
    /cache/pillow-13.0.0-cp313-cp313-manylinux_2_28_x86_64.whl
"$python" -I -m pip uninstall -q -y pip
stdlib=$bundle/python/lib/python3.13
rm -rf "$bundle/python/include" "$bundle/python/share" "$bundle/python/lib/pkgconfig" \
    "$bundle/python/lib"/itcl* "$bundle/python/lib"/tcl* "$bundle/python/lib"/tk* \
    "$bundle/python/lib"/thread* "$bundle/python/lib"/libtcl* "$bundle/python/lib"/libtk* \
    "$stdlib/test" "$stdlib/idlelib" "$stdlib/tkinter" "$stdlib/turtledemo" \
    "$stdlib/ensurepip" "$stdlib/lib2to3" "$stdlib/pydoc_data" \
    "$stdlib/lib-dynload"/_tkinter* "$stdlib/config-3.13-x86_64-linux-gnu"
find "$bundle/python" -name __pycache__ -type d -prune -exec rm -rf {} +
"$python" -I -c 'import PIL.Image, wave, json, hashlib; print("python", __import__("sys").version.split()[0], "pillow", PIL.__version__)'

echo "== Resources"
python3 /src/packaging/stage_resources.py --dest "$bundle/resources" --host linux-x86_64 --tools "$tools"
install -Dm644 /src/packaging/THIRD-PARTY.md "$bundle/THIRD-PARTY.md"
install -m644 /src/LICENSE "$bundle/LICENSE"
install -m644 "$bundle/python/LICENSE.txt" "$bundle/python-LICENSE.txt" 2>/dev/null || true

echo "== Smoke build from the AppDir"
"$appdir/AppRun" --cart "$bundle/resources/carts/stdlib.p8" --build-dir "$work/smoke" \
    --format both --overwrite --build > "$work/smoke.log" 2>&1 || {
    cat "$work/smoke.log"
    exit 1
}
test -s "$work/smoke/output/Orrery.cia" && test -s "$work/smoke/output/Orrery.3dsx"
find "$work" -maxdepth 1 -name '*.pyc' -delete

echo "== AppImage"
rm -f /out/P8VC_Builder-x86_64.AppImage
(cd "$work" && ARCH=x86_64 ./appimagetool-x86_64.AppImage --no-appstream \
    --runtime-file /cache/runtime-x86_64 "$appdir" /out/P8VC_Builder-x86_64.AppImage > "$work/appimagetool.log" 2>&1) || {
    cat "$work/appimagetool.log"
    exit 1
}
cp "$work/smoke.log" /out/appimage-container-smoke.log
ls -l /out/P8VC_Builder-x86_64.AppImage
