#!/bin/bash
# Rebuild data/shadercache with Microsoft's HLSL compiler. Run after any change to
# runtime/gx/shadergen.cpp (and bump kScrShaderGeneratorId in runtime/gx/shader_cache.h).
#
# Never fill it with the Linux build's --precompile-shaders: that is vkd3d-shader, whose
# bytecode is what v0.5.7 shipped when Intel's HD 4600 driver crashed while preloading it
# (issue 28).
#
# Runs the Windows build under Wine with a native d3dcompiler_47.dll:
#   tools/build_shadercache.sh [-e out-windows/SonicColorsRecomp.exe] [-d d3dcompiler_47.dll]
# The DLL (64-bit, Microsoft's) defaults to the winetricks cache (winetricks d3dcompiler_47).
#
# Deletes nothing: the old cache is moved into the work folder, whose path is printed.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
exe=$root/out-windows/SonicColorsRecomp.exe
dll=${D3DCOMPILER_DLL:-$HOME/.cache/winetricks/d3dcompiler_47/d3dcompiler_47.dll}
while getopts "e:d:" o; do
    case $o in e) exe=$OPTARG ;; d) dll=$OPTARG ;; *) exit 2 ;; esac
done
command -v wine >/dev/null || { echo "error: wine is required" >&2; exit 1; }
[ -f "$exe" ] || { echo "error: no Windows build at $exe" >&2; exit 1; }
[ -f "$dll" ] || { echo "error: no Microsoft d3dcompiler_47.dll at $dll (use -d)" >&2; exit 1; }

work=$(mktemp -d -t scr-shadercache.XXXXXX)
mkdir "$work/app" "$work/cache"
cp "$exe" "$(dirname "$exe")"/*.dll "$work/app/"
cp "$dll" "$work/app/d3dcompiler_47.dll"
cp "$root"/data/shadercache/{*_keys.bin,README.md} "$work/cache/"
export WINEPREFIX=$work/pfx WINEDEBUG=-all WINEDLLOVERRIDES="d3dcompiler_47=n;mscoree,mshtml="
run() { (cd "$work/app" && DISPLAY= WAYLAND_DISPLAY= wine SonicColorsRecomp.exe "$1" "Z:$work/cache" 2>/dev/null); }
run --precompile-shaders
run --check-shader-cache   # nothing is replaced unless this passes

mv "$root/data/shadercache" "$work/old"
cp -r "$work/cache" "$root/data/shadercache"
echo "data/shadercache: $(find "$root/data/shadercache" -name '*.cso' | wc -l) shaders"
echo "previous cache and temporary files: $work"
