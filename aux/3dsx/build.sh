#!/usr/bin/env bash
set -euo pipefail
exec toolbox run --container devkitpro bash -l -s -- "$@" <<'BUILD'
set -euo pipefail
export LC_ALL=C
elf=$1
icon=$2
output=$3
title=$4
publisher=${5:-P8VC}
shift 5
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
echo 'P8VC_PROGRESS 3dsx.stage'
mkdir -p "$stage/romfs/game"
cp "$1" "$stage/romfs/game/game.p8"
cp "$2" "$stage/romfs/game/game.src"
shift 2
if (( $# )); then
    cp "$@" "$stage/romfs/game/"
fi
echo 'P8VC_PROGRESS 3dsx.smdh'
smdhtool --create "$title" "PICO-8 Virtual Console" "$publisher" "$icon" "$stage/icon.smdh"
echo 'P8VC_PROGRESS 3dsx.pack'
3dsxtool "$elf" "$output" --smdh="$stage/icon.smdh" --romfs="$stage/romfs"
BUILD
