#!/usr/bin/env bash
set -euo pipefail
workdir=${1:?Build via meson compile -C build/meson lovepotion}
mkdir -p "$workdir"
cp "$4" "$workdir/romfs.patch"
for header in "$6" "$7"; do
    if ! cmp -s "$header" "$workdir/$(basename "$header")"; then cp "$header" "$workdir/"; fi
done

# Run everything, including the cross-CMake wrapper, in the toolbox.
toolbox run --container devkitpro bash -l -s -- "$workdir" <<'BUILD'
set -euo pipefail
cd "$1"

fetch_source() {
    local repo=$1 revision=$2 dir=$3
    if [[ ! -d "$dir/.git" ]]; then
        git init -q "$dir"
        git -C "$dir" fetch --depth=1 "https://github.com/$repo.git" "$revision"
        git -C "$dir" checkout -q --detach FETCH_HEAD
    fi
    if [[ $(git -C "$dir" rev-parse HEAD) != "$revision" ]]; then
        echo "Unexpected revision in $dir. Move it aside before rebuilding." >&2
        exit 1
    fi
}

fetch_source lovebrew/lovepotion 7f2b36a4fb472287dbb9c55151dbd8b26410b376 lovepotion
fetch_source love2d/lua-https e1b77046dd3cf1a9f61ddeb63cb39d47c844c089 lua-https

for header in mixer.hpp ndsp.hpp; do
    if ! cmp -s "$header" "lovepotion/source/$header"; then cp "$header" lovepotion/source/; fi
done

# Always apply to the pinned version, including on incremental builds.
sources=(source/main.cpp source/objects/texture/wrap_texture.cpp source/modules/filesystem/physfs/filesystem.cpp source/modules/love/scripts/callbacks.lua)
mkdir -p pristine
git -C lovepotion archive HEAD "${sources[@]}" | tar -x -C pristine
sed -i 's/\r$//' pristine/source/modules/love/scripts/callbacks.lua pristine/source/main.cpp
patch -s -d pristine -p1 < romfs.patch
for file in "${sources[@]}"; do
    if ! cmp -s "pristine/$file" "lovepotion/$file"; then
        cp "pristine/$file" "lovepotion/$file"
    fi
done

# Upstream applies a LuaSocket patch at configure time. Normalize a trailing
# space in the disposable source copy so the unix.h deletion matches.
header=lovepotion/libraries/luasocket/libluasocket/unix.h
if grep -q 'new $' "$header"; then
    sed -i 's/new $/new/' "$header"
fi

# Configure once. Reconfiguring on every build reapplies the LuaSocket patch.
if [[ ! -f 3ds/build.ninja ]]; then
    "$DEVKITPRO/portlibs/3ds/bin/arm-none-eabi-cmake" \
        -S lovepotion -B 3ds -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        "-DFETCHCONTENT_SOURCE_DIR_LUA-HTTPS=$PWD/lua-https"
fi
cmake --build 3ds --parallel 10
BUILD

cp "$workdir/3ds/lovepotion.elf" "$2"
cp "$workdir/3ds/lovepotion.3dsx" "$3"
tar -C "$workdir/lovepotion/platform/ctr" -cf "$5" romfs icon.png
