#!/bin/sh
# Runs inside registry.fedoraproject.org/fedora:43; see packaging/windows/build.sh --test.
# Unpacks the portable zip and runs a real batch build with Wine, using only
# what the zip ships (embedded Python, Windows makerom/bannertool/3dsxtool),
# then checks the packages with packaging/verify_package.py.
set -eu

dnf -y -q install wine-core wine-filesystem unzip python3-pillow \
    xorg-x11-server-Xvfb xwd ImageMagick > /dev/null
export WINEPREFIX=/tmp/wineprefix WINEDEBUG=-all
wineboot --init > /dev/null 2>&1 || true
# Let prefix creation finish; a first GUI launch otherwise races it.
wineserver -w

rm -rf /tmp/p8vc && mkdir -p /tmp/p8vc/carts
unzip -q /out/P8VC_Builder-windows-x86_64.zip -d /tmp/p8vc
# A cart path with spaces, as Windows users commonly have.
cp /src/carts/stdlib.p8 "/tmp/p8vc/carts/My Carts stdlib.p8"

cd "/tmp/p8vc/P8VC Builder"
status=0
wine p8vc-builder.exe --cart 'Z:\tmp\p8vc\carts\My Carts stdlib.p8' --build-dir 'Z:\tmp\p8vc\out dir' \
    --format both --vc-banner --overwrite --build > /out/windows-wine-smoke.log 2>&1 || status=$?
tr -d '\r' < /out/windows-wine-smoke.log | grep -E 'Project:|python.exe|exported|rror' | cut -c1-220 || true
[ "$status" -eq 0 ] || { echo "wine-smoke: builder exited with $status" >&2; exit 1; }
python3 -B /src/packaging/verify_package.py "/tmp/p8vc/out dir/output" \
    --title "Orrery" --internal-title "Orrery" --product-code ORRE --unique-id 0xF8CAF

# The batch run left a display-less wineserver session behind; a GUI started in
# it would never reach the X server, so start a fresh session.
wineserver -k || true
wineserver -w || true

# Render the real GUI through qwindows.dll (offscreen batch mode has no
# Windows font backend, so --screenshot is not representative there).
Xvfb :99 -screen 0 1024x768x24 > /dev/null 2>&1 &
xvfb=$!
export DISPLAY=:99
for _ in $(seq 1 50); do [ -S /tmp/.X11-unix/X99 ] && break; sleep 0.2; done
wine p8vc-builder.exe > /tmp/gui.log 2>&1 &
shown=
for _ in $(seq 1 24); do
    sleep 5
    xwd -root -silent | magick xwd:- /tmp/gui.png
    if [ "$(stat -c %s /tmp/gui.png)" -gt 5000 ]; then shown=1; break; fi
done
sleep 3
xwd -root -silent | magick xwd:- /out/windows-gui-wine.png
wineserver -k || true
kill "$xvfb" 2>/dev/null || true
[ -n "$shown" ] || { tr -d '\r' < /tmp/gui.log | tail -20 >&2; echo "wine-smoke: main window never appeared" >&2; exit 1; }
echo "wine-smoke: OK"
