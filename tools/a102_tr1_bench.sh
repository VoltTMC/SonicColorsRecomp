#!/usr/bin/env bash
# A102: post-A101 matched TR1 — baseline (mat reuse off, A5f off) vs candidates vs after.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
NAND="${SCR_NAND:-out/test_nand}"
TIMEOUT_S="${SCR_A102_TIMEOUT:-90}"
SCRIPT="${SCR_A102_INPUT:-tools/a5q_tr1_enter.txt}"
MODE="${1:-}"
OUT_ROOT="${SCR_A102_OUT:-out/a102_repro}"
RUN_ID="${SCR_A102_RUN:-}"

common=(
  ./out/SonicColorsRecomp
  --skip-launcher --scale 1 --no-vsync
  --nand "$NAND" --mute --renderer vulkan
  --input-script "$SCRIPT"
  --shots 10 --shots-start 1800
)
prof=(SCR_A5A_PROF=1 SCR_A5B_PROF=1 SCR_A5C_BP_PROFILE=1 SCR_A7Z_NO_OVERLAY=1)

run_one() {
  local tag="$1"; shift
  if [[ -n "$RUN_ID" ]]; then tag="${tag}_r${RUN_ID}"; fi
  local dest="${OUT_ROOT}/${tag}"
  mkdir -p "$dest"
  rm -f out/a102_vk_shot_*.bmp "${dest}/"*.bmp
  set +e
  # Inner `env` adds vars on top of run_nvidia_clean's env -i baseline (same as a101).
  timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 \
    SCR_VK_SHOT_PREFIX=out/a102_vk_shot "$@" "${common[@]}" \
    | tee "${dest}/run.log"
  set -e
  cp -f out/a102_vk_shot_*.bmp "$dest/" 2>/dev/null || true
  rg -n "A102-|A5f-|A5e-present:|A97-|unique_xfb|unsup=|A100-stall|DEVICE_LOST" "${dest}/run.log" \
    | tail -80 || true
}

case "$MODE" in
  # Post-A101 reference: A5a–e default-on; A5f off; mat reuse off.
  baseline) run_one baseline "${prof[@]}" SCR_A5F_DEFERRED_BP=0 SCR_A102_MAT_REUSE=0 ;;
  a5f_on)   run_one a5f_on "${prof[@]}" SCR_A5F_DEFERRED_BP=1 SCR_A102_MAT_REUSE=0 ;;
  mat_on)   run_one mat_on "${prof[@]}" SCR_A5F_DEFERRED_BP=0 SCR_A102_MAT_REUSE=1 ;;
  after)    run_one after "${prof[@]}" ;;  # process defaults (mat reuse on, A5f off)
  compare)
    python3 - <<'PY'
from pathlib import Path
import re, os
root = Path(os.environ.get('SCR_A102_OUT', 'out/a102_repro'))
target = int(os.environ.get('SCR_A102_MATCH_FIFO', '80000000'))
tags = [p.name for p in sorted(root.iterdir()) if p.is_dir() and (p/'run.log').exists()]
for tag in tags:
    log = root / tag / 'run.log'
    best = None
    for ln in log.read_text(errors='ignore').splitlines():
        if 'A5e-present:' not in ln: continue
        fi = re.search(r'fifoIn=(\d+)', ln)
        if not fi: continue
        fi = int(fi.group(1))
        m = re.search(
            r'topDecodeMs=([0-9.]+).*?catMs cp=([0-9.]+) xfImm=([0-9.]+) xfIdx=([0-9.]+) '
            r'bp=([0-9.]+) dl=([0-9.]+) draw=([0-9.]+)', ln)
        if not m: continue
        a102 = None
        row = (abs(fi - target), fi, float(m.group(1)), float(m.group(3)), float(m.group(5)),
               float(m.group(7)))
        if best is None or row[0] < best[0]: best = row
    if not best:
        print(tag, 'no rows'); continue
    text = log.read_text(errors='ignore')
    a102s = [ln for ln in text.splitlines() if 'A102-' in ln and 'matReuse=' in ln]
    print(f"{tag}: fifoIn={best[1]} topDecode={best[2]} xfImm={best[3]} bp={best[4]} draw={best[5]}")
    if a102s: print(' ', a102s[-1][-220:])
PY
    ;;
  *) echo "usage: $0 baseline|a5f_on|mat_on|after|compare" >&2; exit 2 ;;
esac
