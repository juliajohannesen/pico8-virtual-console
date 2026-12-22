#!/bin/sh
# Build build/dist/P8VC_Builder-windows-x86_64.zip in a Fedora MinGW container.
#
# The zip holds a portable folder: p8vc-builder.exe with Qt, the embeddable
# CPython with Pillow, the prebuilt ARM runtime and Windows packaging tools.
# Pass --test to also run a real batch build of it under Wine.
set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
cache=$root/build/packaging-cache
out=$root/build/dist
. "$root/packaging/container-engine.sh"

"$root/packaging/fetch.sh" "$cache"
mkdir -p "$out"

"$engine" run --rm \
    -v "$root:/src:ro,z" \
    -v "$cache:/cache:ro,z" \
    -v "$out:/out:z" \
    registry.fedoraproject.org/fedora:43 \
    sh /src/packaging/windows/container.sh

if [ "${1:-}" = "--test" ]; then
    "$engine" run --rm \
        -v "$root:/src:ro,z" \
        -v "$out:/out:z" \
        registry.fedoraproject.org/fedora:43 \
        sh /src/packaging/windows/wine-smoke.sh
fi
