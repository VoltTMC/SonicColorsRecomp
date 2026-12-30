#!/bin/bash
# Steam Deck / SteamOS Linux build.
#
# CachyOS glibc stamps every executable as x86-64-v4 (AVX-512) and GLIBC_2.44.
# The Deck is Zen 2 (AVX2 only) with glibc 2.41, so the kernel reports
# "No such file or directory" for a file that is there. This script compiles
# in Ubuntu 24.04 (glibc 2.39) with -march=x86-64-v3 and writes:
#   out-deck/SonicColorsRecomp
#   dist/SonicColorsRecomp-<version>-linux-x86_64.AppImage
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)

if [[ "${1:-}" != "--inside" ]]; then
    if command -v podman >/dev/null; then runtime=podman
    elif command -v docker >/dev/null; then runtime=docker
    else echo "podman or docker is required" >&2; exit 1; fi
    exec "$runtime" run --rm --network=host \
        -e SCR_VERSION="${SCR_VERSION:-}" \
        -e SCR_ALLOW_ONLINE="${SCR_ALLOW_ONLINE:-0}" \
        -v "$root":/src -w /src \
        ubuntu:24.04 bash /src/tools/build_linux_v3.sh --inside
fi

export DEBIAN_FRONTEND=noninteractive
apt-get update
apt-get install -y --no-install-recommends \
    build-essential clang lld cmake ninja-build python3 \
    curl ca-certificates pkg-config xz-utils file binutils \
    autoconf automake libtool libjson-perl flex bison \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev libxxf86vm-dev libxtst-dev \
    libwayland-dev libegl-dev wayland-protocols libxkbcommon-dev libdecor-0-dev \
    libpulse-dev libasound2-dev libdbus-1-dev libudev-dev libdrm-dev libgbm-dev libvulkan-dev

online=OFF; [ "${SCR_ALLOW_ONLINE:-0}" = 1 ] && online=ON   # development packages only
# --fresh: never reuse an answer an older container left in CMakeCache.txt
cmake --fresh --preset linux-v3 -DSCR_ONLINE=$online
# Both switch themselves off quietly when a package is missing: v0.5.8 shipped without them
# although the development build has them.
grep -q '^SCR_LLD:FILEPATH=/' build/linux-v3/CMakeCache.txt \
    || { echo "error: ld.lld not found, ThinLTO would be off" >&2; exit 1; }
grep -rqs --include=SDL_build_config.h '^#define SDL_VIDEO_DRIVER_WAYLAND 1' build/linux-v3/_deps/sdl3-build \
    || { echo "error: SDL was configured without Wayland" >&2; exit 1; }
cmake --build --preset linux-v3 --target SonicColorsRecomp music_asset

exe=/src/out-deck/SonicColorsRecomp
isa=$(readelf -n "$exe" | sed -n '/x86 ISA needed:/s/.*needed: //p')
echo "ISA needed: ${isa:-none}"
case "$isa" in
    *v4*) echo "error: binary still requires x86-64-v4" >&2; exit 1 ;;
esac
if objdump -T "$exe" | grep -Eq 'GLIBC_2\.(4[0-9]|[5-9][0-9])'; then
    echo "error: binary needs glibc newer than 2.39" >&2
    objdump -T "$exe" | grep -E 'GLIBC_2\.(4[0-9]|[5-9][0-9])' >&2
    exit 1
fi

tools/package_linux.sh -b /src/build/linux-v3 -o /src/out-deck
