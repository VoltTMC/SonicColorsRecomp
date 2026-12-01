#!/usr/bin/env bash
# A5p: warm lookup + pipeline cache (RTX 3080). A5o sticky on as baseline.
# Usage:
#   tools/a5p_tr1_bench.sh baseline|lookup|pipecache|both|a5o_off|cold_cache|warm_cache|compare
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
NAND="${SCR_NAND:-out/test_nand}"
TIMEOUT_S="${SCR_A5P_TIMEOUT:-90}"
SCRIPT="${SCR_A5P_INPUT:-tools/a4k_tr1_explore.txt}"
MODE="${1:-}"

common=(
  ./out/SonicColorsRecomp
  --skip-launcher --scale 1 --no-vsync
  --nand "$NAND" --mute --renderer vulkan
  --input-script "$SCRIPT"
  --shots 10 --shots-start 1800
)

a5=(
  SCR_A5A_DIRECT=1 SCR_A5C_DIRECT_BP=1 SCR_A5D_DIRECT_HOT=1 SCR_A5D_DIRECT_KSEL=1
  SCR_A5E_DIRECT_TEXOBJ=1 SCR_A5F_DEFERRED_BP="${SCR_A5F_DEFERRED_BP:-0}"
  SCR_A5G_DIRECT_INDEXED_XF=1 SCR_A5H_INDEXED_XF_PLAYBACK=1 SCR_A5I_INDEXED_XF_APPLY=1
  SCR_A5J_INDEXED_XF_DISPATCH=1 SCR_A5K_INDEXED_XF_FLUSH_OPT=1
  SCR_A5L_VULKAN_DRAW_OPT=1 SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT=1
  SCR_A5N_VULKAN_XF_UPLOAD_OPT=1
  SCR_A5O_VULKAN_SHADER_PIPE_OPT=1 SCR_A5O_VULKAN_GEOMETRY_COPY_OPT=0
  SCR_A5A_PROF=1 SCR_A5B_PROF=1 SCR_A5C_BP_PROFILE=1
  SCR_A4M_PROF=1 SCR_A4N_PROF=1
)

run_one() {
  local tag="$1"
  shift
  mkdir -p "out/a5p_${tag}"
  rm -f out/a5p_vk_shot_*.bmp "out/a5p_${tag}/"*.bmp
  set +e
  timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 \
    SCR_VK_SHOT_PREFIX=out/a5p_vk_shot "$@" \
    "${common[@]}" | tee "out/a5p_${tag}/run.log"
  set -e
  cp -f out/a5p_vk_shot_*.bmp "out/a5p_${tag}/" 2>/dev/null || true
  rg -n "A5p-|A5o-|A5n-|A5l-|unique_xfb|shHash|shCmp|pipeCreate|cache" \
    "out/a5p_${tag}/run.log" | tail -220 || true
}

case "$MODE" in
  baseline)
    run_one baseline "${a5[@]}" \
      SCR_A5P_VULKAN_SHADER_LOOKUP_OPT=0 SCR_A5P_VULKAN_PIPELINE_CACHE_OPT=0
    ;;
  lookup)
    run_one lookup "${a5[@]}" \
      SCR_A5P_VULKAN_SHADER_LOOKUP_OPT=1 SCR_A5P_VULKAN_PIPELINE_CACHE_OPT=0
    ;;
  pipecache)
    run_one pipecache "${a5[@]}" \
      SCR_A5P_VULKAN_SHADER_LOOKUP_OPT=0 SCR_A5P_VULKAN_PIPELINE_CACHE_OPT=1
    ;;
  both)
    run_one both "${a5[@]}" \
      SCR_A5P_VULKAN_SHADER_LOOKUP_OPT=1 SCR_A5P_VULKAN_PIPELINE_CACHE_OPT=1
    ;;
  a5o_off)
    run_one a5o_off \
      SCR_A5A_DIRECT=1 SCR_A5C_DIRECT_BP=1 SCR_A5D_DIRECT_HOT=1 SCR_A5D_DIRECT_KSEL=1 \
      SCR_A5E_DIRECT_TEXOBJ=1 SCR_A5G_DIRECT_INDEXED_XF=1 SCR_A5H_INDEXED_XF_PLAYBACK=1 \
      SCR_A5I_INDEXED_XF_APPLY=1 SCR_A5J_INDEXED_XF_DISPATCH=1 SCR_A5K_INDEXED_XF_FLUSH_OPT=1 \
      SCR_A5L_VULKAN_DRAW_OPT=1 SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT=1 SCR_A5N_VULKAN_XF_UPLOAD_OPT=1 \
      SCR_A5O_VULKAN_SHADER_PIPE_OPT=0 SCR_A5O_VULKAN_GEOMETRY_COPY_OPT=0 \
      SCR_A5P_VULKAN_SHADER_LOOKUP_OPT=1 SCR_A5P_VULKAN_PIPELINE_CACHE_OPT=0 \
      SCR_A4M_PROF=1 SCR_A4N_PROF=1
    ;;
  cold_cache)
    run_one cold_cache "${a5[@]}" \
      SCR_A5P_VULKAN_SHADER_LOOKUP_OPT=1 SCR_A5P_VULKAN_PIPELINE_CACHE_OPT=1 \
      SCR_A5P_VULKAN_PIPELINE_CACHE_RESET=1
    ;;
  warm_cache)
    run_one warm_cache "${a5[@]}" \
      SCR_A5P_VULKAN_SHADER_LOOKUP_OPT=1 SCR_A5P_VULKAN_PIPELINE_CACHE_OPT=1
    ;;
  compare)
    python3 - <<'PY'
from pathlib import Path
import re
for tag in ('baseline','lookup','pipecache','both','a5o_off','cold_cache','warm_cache'):
    log=Path(f'out/a5p_{tag}/run.log')
    if not log.exists():
        print(tag,'missing'); continue
    text=log.read_text(errors='ignore')
    xs=[float(m.group(1)) for m in re.finditer(r'unique_xfb ([0-9.]+)', text)]
    mid=[x for x in xs if 3<=x<=25]
    title=[x for x in xs if x>=50]
    print(f'{tag}: title_n={len(title)} title_mean={sum(title)/len(title) if title else 0:.2f} mid_n={len(mid)} mid_mean={sum(mid)/len(mid) if mid else 0:.2f}')
    for key in ('A5p-present:','A5o-present:','A5n-present:','A5l-present:'):
        lines=[ln for ln in text.splitlines() if key in ln]
        if lines: print(' ', lines[-1][lines[-1].find(key):][:750])
PY
    ;;
  *)
    echo "usage: $0 baseline|lookup|pipecache|both|a5o_off|cold_cache|warm_cache|compare" >&2
    exit 2
    ;;
esac
