#!/bin/sh
# Build build/dist/P8VC_Builder-x86_64.AppImage in an Ubuntu 22.04 container.
#
# The AppImage bundles Qt, a relocatable CPython with Pillow, the prebuilt ARM
# runtime and the host packaging tools, so it needs no Python, Qt, Meson or
# Toolbx on the user's machine. Ubuntu 22.04 sets the glibc floor (2.35).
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
    docker.io/library/ubuntu:22.04 \
    sh /src/packaging/appimage/container.sh
