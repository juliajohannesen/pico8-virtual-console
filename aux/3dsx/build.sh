#!/usr/bin/env bash
set -euo pipefail
exec toolbox run --container devkitpro bash -l -s -- "$@" <<'BUILD'
set -euo pipefail
export LC_ALL=C
elf=$1
icon=$2
output=$3
title=$4
shift 4
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
mkdir -p "$stage/romfs/game"
cp "$1" "$stage/romfs/game/game.p8"
cp "$2" "$stage/romfs/game/game.src"
shift 2
cp "$@" "$stage/romfs/game/"
smdhtool --create "$title" "PICO-8 Virtual Console" P8VC "$icon" "$stage/icon.smdh"
3dsxtool "$elf" "$output" --smdh="$stage/icon.smdh" --romfs="$stage/romfs"
BUILD
