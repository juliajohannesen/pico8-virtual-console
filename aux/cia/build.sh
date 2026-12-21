#!/usr/bin/env bash
set -euo pipefail
exec toolbox run --container devkitpro bash -l -s -- "$@" <<'BUILD'
set -euo pipefail
export LC_ALL=C
work=$1
mkdir -p "$work"
stage=$(mktemp -d "$PWD/$work/stage.XXXXXXXX")
trap 'rm -rf "$stage"' EXIT
cp "$2" "$stage/runtime.elf"
cp "$3" "$stage/icon.png"
cp "$4" "$stage/title.rsf"
mkdir -p "$stage/romfs/game"
title=$5
output="$PWD/$6"
cp "$7" "$stage/romfs/game/game.p8"
cp "$8" "$stage/romfs/game/game.src"
shift 8
cp "$@" "$stage/romfs/game/"
cd "$work"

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

python - <<'PY'
import wave
from PIL import Image
with Image.open("icon.png") as icon:
    banner = Image.new("RGB", (256, 128), "#191929")
    icon = icon.convert("RGBA").resize((96, 96), Image.Resampling.NEAREST)
    banner.paste(icon, (80, 16), icon)
    banner.save("banner.png")
with wave.open("silent.wav", "wb") as sound:
    sound.setparams((1, 2, 16000, 0, "NONE", "NONE"))
    sound.writeframes(bytes(3200))
PY
"$banner" makesmdh -s "$title" -l "$title" -p "P8VC" -i icon.png -o icon.icn
"$banner" makebanner -i banner.png -a silent.wav -o banner.bnr
./makerom -f cia -rsf title.rsf -elf runtime.elf -icon icon.icn -banner banner.bnr -o "$output"
BUILD
