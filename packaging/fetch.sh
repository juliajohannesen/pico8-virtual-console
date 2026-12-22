#!/bin/sh
# Download every third-party packaging input into a cache and verify it.
# Usage: packaging/fetch.sh [cache-dir]   (default: build/packaging-cache)
#
# Hashes are the upstream-published digests where the publisher provides one
# (python.org API, GitHub release digests); source tarballs and the older
# linuxdeploy-plugin-qt release predate those and are pinned on first download.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
cache=${1:-$root/build/packaging-cache}
mkdir -p "$cache"

while read -r name sha url; do
    case $name in ''|'#'*) continue ;; esac
    file=$cache/$name
    if [ ! -s "$file" ]; then
        echo "fetch: $name"
        curl -fsSL --retry 3 -o "$file.part" "$url"
        mv "$file.part" "$file"
    fi
    echo "$sha  $file" | sha256sum -c --quiet - || {
        echo "fetch: checksum mismatch for $name" >&2
        exit 1
    }
done <<'EOF'
# name                                                     sha256                                                            url
python-3.13.17-embed-amd64.zip                             9e35319bffedab8b36ad44d8f377cb4f1733bcec257a0b6d04d94f01486ddb38  https://www.python.org/ftp/python/3.13.17/python-3.13.17-embed-amd64.zip
cpython-3.13.18-linux-x86_64.tar.gz                        b56ceb4fc1d8f0c49b7bd4dc91cd176bad7b86a88b9fc509bae6b10b3ee36692  https://github.com/astral-sh/python-build-standalone/releases/download/20261124/cpython-3.13.18%2B20261124-x86_64-unknown-linux-gnu-install_only_stripped.tar.gz
pillow-13.0.0-cp313-cp313-win_amd64.whl                    9dda0788a9932776a75d8bcc020076edc308ce2508b51f6739a45e3158b3fc42  https://files.pythonhosted.org/packages/d7/ed/1b16fb66a37e1b9e41370b93b2c614c7da761a5b2a41dc333f7af4639962/pillow-13.0.0-cp313-cp313-win_amd64.whl
pillow-13.0.0-cp313-cp313-manylinux_2_28_x86_64.whl        5f56499c1a74d2b862beb0c33b8016f99d095858455df9d21583bbbc1c15b582  https://files.pythonhosted.org/packages/ef/fe/f5cdaa2d1c4086e757430f368c271a58ee29cfe7378e7ae7b9d964015c25/pillow-13.0.0-cp313-cp313-manylinux_2_27_x86_64.manylinux_2_28_x86_64.whl
makerom-v0.19.0-win_x86_64.zip                             88df4455e60556374e202d507f54ee03fac7493ec9554ab853157524b6d69db0  https://github.com/3DSGuy/Project_CTR/releases/download/makerom-v0.19.0/makerom-v0.19.0-win_x86_64.zip
bannertool-1.2.3-windows.zip                               d0f277bd875e2ad411844378155d27afe124780fcccbd81d9a594e886e2dd3c4  https://github.com/carstene1ns/3ds-bannertool/releases/download/1.2.3/bannertool-1.2.3-windows.zip
Project_CTR-makerom-v0.19.0.tar.gz                         446bd23919b7e9fa10540a784202d388a0b93ef4d7165f3990481edd2aa2f946  https://github.com/3DSGuy/Project_CTR/archive/refs/tags/makerom-v0.19.0.tar.gz
bannertool-1.2.3-src.tar.gz                                3ae61ff21c7762e75ba37a57f248cc0d6a9d4bff92207c57f7420a86dfbd08e6  https://github.com/carstene1ns/3ds-bannertool/releases/download/1.2.3/bannertool-1.2.3.tar.gz
3dstools-1.3.1.tar.gz                                      a1eab5138ad985f6fb3e999706a51300c363399bb1a83ec5a052958ed74d8f45  https://github.com/devkitPro/3dstools/archive/refs/tags/v1.3.1.tar.gz
linuxdeploy-x86_64.AppImage                                c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d  https://github.com/linuxdeploy/linuxdeploy/releases/download/1-alpha-20251107-1/linuxdeploy-x86_64.AppImage
linuxdeploy-plugin-qt-x86_64.AppImage                      15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724  https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/1-alpha-20250213-1/linuxdeploy-plugin-qt-x86_64.AppImage
appimagetool-x86_64.AppImage                               ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0  https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage
runtime-x86_64                                             2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d  https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64
EOF
echo "fetch: all inputs verified in $cache"
