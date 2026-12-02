#!/usr/bin/env bash
# A83: measure indexed-XF family default-on vs forced-off (matched TR1 window).
# Usage:
#   tools/a83_tr1_bench.sh default|legacy|compare
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
NAND="${SCR_NAND:-out/test_nand}"
TIMEOUT_S="${SCR_A83_TIMEOUT:-90}"
SCRIPT="${SCR_A83_INPUT:-tools/a5q_tr1_enter.txt}"
MODE="${1:-}"

common=(
  ./out/SonicColorsRecomp
  --skip-launcher --scale 1 --no-vsync
  --nand "$NAND" --mute --renderer vulkan
  --input-script "$SCRIPT"
  --shots 10 --shots-start 1800
)

# Prior A5 adapters on for isolation of indexed-XF family; A5l–A5p remain process defaults.
a5=(
  SCR_A5A_DIRECT=1 SCR_A5C_DIRECT_BP=1 SCR_A5D_DIRECT_HOT=1 SCR_A5D_DIRECT_KSEL=1
  SCR_A5E_DIRECT_TEXOBJ=1 SCR_A5F_DEFERRED_BP="${SCR_A5F_DEFERRED_BP:-0}"
  SCR_A5A_PROF=1 SCR_A5B_PROF=1 SCR_A5C_BP_PROFILE=1
  SCR_A7Z_NO_OVERLAY=1
)

run_one() {
  local tag="$1"
  shift
  mkdir -p "out/a83_${tag}" out/a83_compare
  rm -f out/a83_vk_shot_*.bmp "out/a83_${tag}/"*.bmp
  set +e
  timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 \
    SCR_VK_SHOT_PREFIX=out/a83_vk_shot "$@" \
    "${common[@]}" | tee "out/a83_${tag}/run.log"
  set -e
  cp -f out/a83_vk_shot_*.bmp "out/a83_${tag}/" 2>/dev/null || true
  rg -n "A5g-|A5h-|A5i-|A5j-|A5k-|A83|idxXf|xfIdx|fifoBytes|DIRECT_INDEXED|unique_xfb|unsup=" \
    "out/a83_${tag}/run.log" | tail -100 || true
}

case "$MODE" in
  default)
    # A83 process defaults (family ON); do not force SCR_A5G_*=1
    run_one default "${a5[@]}"
    ;;
  legacy)
    run_one legacy "${a5[@]}" \
      SCR_A5G_DIRECT_INDEXED_XF=0 \
      SCR_A5H_INDEXED_XF_PLAYBACK=0 \
      SCR_A5I_INDEXED_XF_APPLY=0 \
      SCR_A5J_INDEXED_XF_DISPATCH=0 \
      SCR_A5K_INDEXED_XF_FLUSH_OPT=0
    ;;
  compare)
    python3 - <<'PY'
from pathlib import Path
import re
for tag in ('legacy', 'default'):
    log = Path(f'out/a83_{tag}/run.log')
    if not log.exists():
        print(tag, 'missing'); continue
    text = log.read_text(errors='ignore')
    xs = [float(m.group(1)) for m in re.finditer(r'unique_xfb ([0-9.]+)', text)]
    title = [x for x in xs if x >= 50]
    print(f'{tag}: title_n={len(title)} title_mean={sum(title)/len(title) if title else 0:.2f}')
    for pat in ('fifoBytesAvoided', 'directIdxXf', 'xfIdx', 'flushMs', 'idxApply', 'A5g-', 'A5k-'):
        for ln in text.splitlines():
            if pat in ln:
                print(' ', ln[-220:])
                break
PY
    ;;
  *)
    echo "usage: $0 default|legacy|compare" >&2
    exit 2
    ;;
esac
