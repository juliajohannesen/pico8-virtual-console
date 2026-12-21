#!/usr/bin/env bash
set -euo pipefail
exec toolbox run --container devkitpro bash -l -s -- "$@" <<'BUILD'
set -euo pipefail
work=$1
elf=$2
icon=$3
project=$(dirname "$4")
shift 4
sources=()
for src in "$@"; do
    if [[ $src == *.cpp ]]; then sources+=("$(realpath "$src")"); fi
done
IFS=';'
echo 'P8VC_PROGRESS native.configure'
"$DEVKITPRO/portlibs/3ds/bin/arm-none-eabi-cmake" -G Ninja -S "$project" -B "$work" \
    -DCMAKE_BUILD_TYPE=Release "-DP8VC_SOURCES=${sources[*]}"
echo 'P8VC_PROGRESS native.compile'
cmake --build "$work"
cp "$work/p8vc.elf" "$elf"
echo 'P8VC_PROGRESS native.icon'
python "$project/icon.py" "$icon"
BUILD
