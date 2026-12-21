#!/usr/bin/env bash
set -euo pipefail
exec toolbox run --container devkitpro bash -l -s -- "$@" <<'BUILD'
set -euo pipefail
export LC_ALL=C
elf=$1
assets=$2
output=$3
shift 3
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
tar -xf "$assets" -C "$stage"
mkdir "$stage/romfs/game"
cp "$@" "$stage/romfs/game/"
smdhtool --create "P8VC Starfall" "PICO-8 Virtual Console" P8VC "$stage/icon.png" "$stage/icon.smdh"
3dsxtool "$elf" "$output" --smdh="$stage/icon.smdh" --romfs="$stage/romfs"
BUILD
