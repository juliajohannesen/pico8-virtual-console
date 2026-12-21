#!/usr/bin/env bash
set -euo pipefail
exec toolbox run --container devkitpro bash -l -s -- "$@" <<'BUILD'
set -euo pipefail
export LC_ALL=C
work=$1
mkdir -p "$work"
echo 'P8VC_PROGRESS cia.stage'
stage=$(mktemp -d "$PWD/$work/stage.XXXXXXXX")
trap 'rm -rf "$stage"' EXIT
cp "$2" "$stage/runtime.elf"
cp "$3" "$stage/title.rsf"
output="$PWD/$4"
cp "$5" "$stage/icon.png"
cp "$6" "$stage/banner.cgfx"
cp "$7" "$stage/title.json"
shift 7
locale_args=()
if [[ $1 == -ueci ]]; then
    cp "$2" "$stage/banner-ue.cgfx"
    locale_args=(-ueci banner-ue.cgfx)
    shift 2
fi
if [[ $1 == -a ]]; then
    cp "$2" "$stage/hover.wav"
    shift 2
fi
mkdir -p "$stage/romfs/game"
cp "$1" "$stage/romfs/game/game.p8"
cp "$2" "$stage/romfs/game/game.src"
shift 2
if (( $# )); then
    cp "$@" "$stage/romfs/game/"
fi
cd "$work"

echo 'P8VC_PROGRESS cia.tools'
# Cache verified Linux x86-64 release archives in Meson's private directory.
fetch() {
    local url=$1 hash=$2 file=${1##*/}
    if [[ ! -f "$file" ]]; then
        curl -fsSL --retry 2 "$url" -o "$file.tmp"
        mv "$file.tmp" "$file"
    fi
    echo "$hash  $file" | sha256sum -c -
    bsdtar -xf "$file" -C "$stage"
}
fetch https://github.com/3DSGuy/Project_CTR/releases/download/makerom-v0.19.0/makerom-v0.19.0-ubuntu_x86_64.zip \
    287b809dec064e0ad597e3d272c49ecb7eed41693d5ee6fef9d8a8aa24c2497e
fetch https://github.com/carstene1ns/3ds-bannertool/releases/download/1.2.3/bannertool-1.2.3-linux.tar.gz \
    748519d200519db18e9fd00c332ac32f5411e41230258291e89953a76c1f7155
cd "$stage"
banner=./bannertool-1.2.3-linux/bannertool
chmod +x ./makerom "$banner"

echo 'P8VC_PROGRESS cia.icon'
python - "$banner" <<'PY'
import json
from pathlib import Path
import subprocess
import sys
import wave

with open("title.json", encoding="utf-8") as source:
    title = json.load(source)
subprocess.run([sys.argv[1], "makesmdh", "-s", title["short_title"],
                "-l", title["long_title"], "-p", title["publisher"],
                "-i", "icon.png", "-o", "icon.icn"], check=True)
if not Path("hover.wav").exists():
    with wave.open("hover.wav", "wb") as sound:
        sound.setparams((1, 2, 16000, 0, "NONE", "NONE"))
        sound.writeframes(bytes(3200))
PY
echo 'P8VC_PROGRESS cia.banner'
"$banner" makebanner -ci banner.cgfx "${locale_args[@]}" -a hover.wav -o banner.bnr
echo 'P8VC_PROGRESS cia.makerom'
./makerom -f cia -rsf title.rsf -elf runtime.elf -icon icon.icn -banner banner.bnr -o "$output"
BUILD
