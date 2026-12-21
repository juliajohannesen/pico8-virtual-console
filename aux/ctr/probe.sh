#!/usr/bin/env bash
# P8VC container environment probe.
#
# Emits machine-readable lines:
#   P8VC_CHECK <status>|<name>|<detail>|<remedy>
# where status is one of ok, info, warn, error.
#
# It is normally streamed through Toolbx:
#   toolbox run --container devkitpro bash -l -s -- <repo> [build-dir]
# and can also be executed directly for diagnostics:
#   aux/ctr/probe.sh --repo <repo> [--build-dir <build-dir>]

set -u
export LC_ALL=C

repo=""
build_dir=""

while [ "$#" -gt 0 ]; do
    case "$1" in
        --repo)
            repo=${2:-}
            shift 2 || shift
            ;;
        --repo=*)
            repo=${1#--repo=}
            shift
            ;;
        --build-dir)
            build_dir=${2:-}
            shift 2 || shift
            ;;
        --build-dir=*)
            build_dir=${1#--build-dir=}
            shift
            ;;
        --)
            shift
            if [ "$#" -gt 0 ] && [ -z "$repo" ]; then
                repo=$1
                shift
            fi
            if [ "$#" -gt 0 ] && [ -z "$build_dir" ]; then
                build_dir=$1
                shift
            fi
            ;;
        -*)
            shift
            ;;
        *)
            if [ -z "$repo" ]; then
                repo=$1
            elif [ -z "$build_dir" ]; then
                build_dir=$1
            fi
            shift
            ;;
    esac
done

if [ -z "$repo" ]; then
    repo=$PWD
fi

sanitize() {
    printf '%s' "$1" | tr '\n\r|' '   '
}

emit() {
    local status=$1
    local name=$2
    local detail=$3
    local remedy=${4:-}
    printf 'P8VC_CHECK %s|%s|%s|%s\n' \
        "$status" "$(sanitize "$name")" "$(sanitize "$detail")" "$(sanitize "$remedy")"
}

resolve_tool() {
    local cmd=$1
    local found=""
    found=$(command -v "$cmd" 2>/dev/null || true)
    if [ -z "$found" ]; then
        for dir in "${DEVKITPRO:-}/tools/bin" "${DEVKITPRO:-}/bin"; do
            if [ -n "${DEVKITPRO:-}" ] && [ -x "$dir/$cmd" ]; then
                found="$dir/$cmd"
                break
            fi
        done
    fi
    printf '%s' "$found"
}

# --- devkitPro environment -------------------------------------------------
if [ -n "${DEVKITPRO:-}" ] && [ -d "$DEVKITPRO" ]; then
    emit ok "DEVKITPRO" "$DEVKITPRO" ""
elif [ -n "${DEVKITPRO:-}" ]; then
    emit error "DEVKITPRO" "DEVKITPRO=$DEVKITPRO is not a directory" \
        "Install devkitPro 3DS packages in the devkitpro container and make sure DEVKITPRO is exported by login shells."
else
    emit error "DEVKITPRO" "DEVKITPRO is not set" \
        "Install devkitPro 3DS packages (3ds-dev) in the devkitpro container; most tools live under /opt/devkitpro."
fi

# arm-none-eabi-cmake
arm_cmake=""
if [ -n "${DEVKITPRO:-}" ] && [ -x "$DEVKITPRO/portlibs/3ds/bin/arm-none-eabi-cmake" ]; then
    arm_cmake="$DEVKITPRO/portlibs/3ds/bin/arm-none-eabi-cmake"
else
    arm_cmake=$(resolve_tool arm-none-eabi-cmake)
fi
if [ -n "$arm_cmake" ] && [ -x "$arm_cmake" ]; then
    emit ok "arm-none-eabi-cmake" "$arm_cmake" ""
else
    emit error "arm-none-eabi-cmake" "arm-none-eabi-cmake was not found" \
        "Install the 3DS toolchain/CMake wrapper in the devkitpro container (for example dkp-pacman -S 3ds-dev)."
fi

# cmake
cmake_bin=$(resolve_tool cmake)
if [ -n "$cmake_bin" ] && [ -x "$cmake_bin" ]; then
    cmake_ver=$("$cmake_bin" --version 2>/dev/null | head -n 1 || true)
    emit ok "cmake" "$cmake_bin ($cmake_ver)" ""
else
    emit error "cmake" "cmake was not found in the container PATH" \
        "Install cmake in the devkitpro container (for example dkp-pacman -S cmake)."
fi

# ninja
ninja_bin=$(resolve_tool ninja)
if [ -n "$ninja_bin" ] && [ -x "$ninja_bin" ]; then
    ninja_ver=$("$ninja_bin" --version 2>/dev/null | head -n 1 || true)
    emit ok "ninja" "$ninja_bin ($ninja_ver)" ""
else
    emit error "ninja" "ninja was not found in the container PATH" \
        "Install ninja in the devkitpro container (for example dkp-pacman -S ninja)."
fi

# python
py_bin=$(resolve_tool python)
if [ -z "$py_bin" ]; then
    py_bin=$(resolve_tool python3)
fi
if [ -n "$py_bin" ] && [ -x "$py_bin" ]; then
    py_ver=$("$py_bin" --version 2>&1 | head -n 1 || true)
    emit ok "python" "$py_bin ($py_ver)" ""
else
    emit error "python" "python was not found in the container PATH" \
        "Install Python 3 in the devkitpro container (for example dkp-pacman -S python)."
fi

# Pillow
if [ -n "$py_bin" ] && [ -x "$py_bin" ]; then
    if "$py_bin" -c 'import PIL' >/dev/null 2>&1; then
        pillow_ver=$("$py_bin" -c 'import PIL; print(getattr(PIL, "__version__", "unknown"))' 2>/dev/null | head -n 1 || true)
        emit ok "Pillow" "Pillow ${pillow_ver:-installed} ($py_bin)" ""
    else
        emit error "Pillow" "Pillow (PIL) is not importable by $py_bin" \
            "Install Pillow in the devkitpro container (for example python -m pip install Pillow)."
    fi
else
    emit error "Pillow" "python is unavailable, so Pillow cannot be checked" \
        "Install Python 3 and Pillow in the devkitpro container."
fi

# libctru and Citro (citro3d / citro2d) libraries
find_library() {
    local libname=$1
    local short=${libname#lib}
    short=${short%.a}
    local dir
    if [ -n "${DEVKITPRO:-}" ]; then
        for dir in "$DEVKITPRO/libctru/lib" "$DEVKITPRO/portlibs/3ds/lib" \
                   "$DEVKITPRO/portlibs/armv6k/lib" "$DEVKITPRO/libctru"; do
            if [ -f "$dir/$libname" ] || [ -f "$dir/$short.pc" ]; then
                printf '%s' "$dir"
                return 0
            fi
        done
    fi
    if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists "$short" 2>/dev/null; then
        local pc_dir
        pc_dir=$(pkg-config --variable=libdir "$short" 2>/dev/null || true)
        printf '%s' "${pc_dir:-pkg-config:$short}"
        return 0
    fi
    if [ -n "${DEVKITPRO:-}" ] && [ -d "$DEVKITPRO" ]; then
        local found
        found=$(find "$DEVKITPRO" -maxdepth 5 -name "$libname" -print -quit 2>/dev/null || true)
        if [ -n "$found" ]; then
            printf '%s' "$(dirname "$found")"
            return 0
        fi
    fi
    return 1
}

ctru_missing=""
ctru_parts=""
if [ -n "${DEVKITPRO:-}" ] && [ -f "$DEVKITPRO/libctru/include/3ds.h" ] && [ -f "$DEVKITPRO/libctru/lib/libctru.a" ]; then
    ctru_parts="libctru"
else
    ctru_missing="libctru"
fi
citro3d_dir=$(find_library libcitro3d.a || true)
if [ -n "$citro3d_dir" ]; then
    ctru_parts="${ctru_parts:+$ctru_parts, }citro3d"
else
    ctru_missing="${ctru_missing:+$ctru_missing, }citro3d"
fi
citro2d_dir=$(find_library libcitro2d.a || true)
if [ -n "$citro2d_dir" ]; then
    ctru_parts="${ctru_parts:+$ctru_parts, }citro2d"
else
    ctru_missing="${ctru_missing:+$ctru_missing, }citro2d"
fi
if [ -z "$ctru_missing" ]; then
    emit ok "libctru/Citro" "$ctru_parts available${citro3d_dir:+ (citro libs: $citro3d_dir)}" ""
else
    emit error "libctru/Citro" "missing: $ctru_missing" \
        "Install the 3DS libraries in the devkitpro container (for example dkp-pacman -S libctru citro3d citro2d)."
fi

# Packaging and download utilities
for tool in curl sha256sum bsdtar smdhtool 3dsxtool; do
    tool_path=$(resolve_tool "$tool")
    if [ -n "$tool_path" ] && [ -x "$tool_path" ]; then
        emit ok "$tool" "$tool_path" ""
    else
        case "$tool" in
            curl)
                remedy="Install curl in the devkitpro container (for example dkp-pacman -S curl)."
                ;;
            sha256sum)
                remedy="Install coreutils in the devkitpro container so sha256sum is available."
                ;;
            bsdtar)
                remedy="Install libarchive-tools (bsdtar) in the devkitpro container."
                ;;
            smdhtool|3dsxtool)
                remedy="Install devkitPro 3DS tools (for example dkp-pacman -S 3dstools) so $tool is available."
                ;;
            *)
                remedy="Install $tool in the devkitpro container."
                ;;
        esac
        emit error "$tool" "$tool was not found in the container PATH" "$remedy"
    fi
done

# Repository visibility
if [ -d "$repo" ]; then
    repo_missing=""
    for rel in meson.build aux/ctr/build.sh aux/cia/build.sh aux/3dsx/build.sh; do
        if [ ! -f "$repo/$rel" ]; then
            repo_missing="${repo_missing:+$repo_missing }$rel"
        fi
    done
    if [ -z "$repo_missing" ]; then
        emit ok "repository visibility" "$repo (meson.build and aux scripts visible)" ""
    else
        emit error "repository visibility" "missing under $repo: $repo_missing" \
            "Run the builder from a complete host checkout path visible inside Toolbx (for example under /home)."
    fi
else
    emit error "repository visibility" "$repo is not visible from the container" \
        "Run the builder from a host checkout path visible inside Toolbx (for example under /home)."
fi

# Cached packaging tools (makerom / bannertool)
makerom_cached=""
bannertool_cached=""
if [ -n "$build_dir" ] && [ -d "$build_dir" ]; then
    for cache_dir in "$build_dir"/p8vc-*.cia.p; do
        [ -d "$cache_dir" ] || continue
        if [ -z "$makerom_cached" ]; then
            for candidate in "$cache_dir"/makerom* "$cache_dir"/./makerom; do
                if [ -f "$candidate" ]; then
                    makerom_cached="$candidate"
                    break
                fi
            done
        fi
        if [ -z "$bannertool_cached" ]; then
            for candidate in "$cache_dir"/bannertool*; do
                if [ -f "$candidate" ]; then
                    bannertool_cached="$candidate"
                    break
                fi
            done
        fi
    done
fi

if [ -n "$makerom_cached" ]; then
    emit ok "makerom" "cached: $makerom_cached (no download required)" ""
elif [ -n "$build_dir" ] && [ -d "$build_dir" ]; then
    emit info "makerom" "not cached under $build_dir/p8vc-*.cia.p; it will be downloaded on the first CIA build" \
        "Ensure curl and network access are available the first time a CIA is built."
else
    emit info "makerom" "build directory not created yet or not supplied; makerom will be downloaded on the first CIA build" \
        "The first CIA build downloads makerom; later builds reuse the cache in the build directory."
fi

if [ -n "$bannertool_cached" ]; then
    emit ok "bannertool" "cached: $bannertool_cached (no download required)" ""
elif [ -n "$build_dir" ] && [ -d "$build_dir" ]; then
    emit info "bannertool" "not cached under $build_dir/p8vc-*.cia.p; it will be downloaded on the first CIA build" \
        "Ensure curl and network access are available the first time a CIA is built."
else
    emit info "bannertool" "build directory not created yet or not supplied; bannertool will be downloaded on the first CIA build" \
        "The first CIA build downloads bannertool; later builds reuse the cache in the build directory."
fi

printf 'P8VC_PROBE_DONE\n'
exit 0
