#!/usr/bin/env bash
# A100: three XFB-paced outdoor runs. Invoked under tools/run_nvidia_clean.sh so the
# discrete-GPU + display env is correct.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
MIN_XFB="${1:-10000}"

run_one() {
  local RUN_ID="$1"
  local OUT="out/a100_repro/runs/${RUN_ID}"
  mkdir -p "$OUT" out/a100_repro/outdoor out/a100_repro/logs
  rm -f out/a100_vk_shot_${RUN_ID}_*.bmp out/a100_vk_shot_${RUN_ID}_*.bmp.json || true
  : > "$OUT/run.log"
  local NAND="out/a100_repro/nand_${RUN_ID}"
  rm -rf "$NAND"
  mkdir -p "$NAND"
  if [[ -d out/test_nand ]]; then cp -a out/test_nand/. "$NAND/" || true; fi

  SCR_VK_SHOT_PREFIX="out/a100_vk_shot_${RUN_ID}" \
  ./out/SonicColorsRecomp --skip-launcher --scale 1 --no-vsync --mute \
    --nand "$NAND" --input-script tools/a5q_tr1_enter.txt \
    --shots 300 --shots-start 1800 --renderer vulkan \
    > "$OUT/run.log" 2>&1 &
  local GPID=$!
  echo "GPID=$GPID RUN=$RUN_ID MIN_XFB=$MIN_XFB" | tee "$OUT/cmd.txt"

  local deadline=$((SECONDS + 1500)) result=timeout f= m=
  while (( SECONDS < deadline )); do
    if ! kill -0 "$GPID" 2>/dev/null; then result=exited; break; fi
    if rg -q "A80: watchdog stall at xfb=" "$OUT/run.log" 2>/dev/null; then result=stall; break; fi
    f=$(rg -o "vulkan gx: frames=[0-9]+" "$OUT/run.log" 2>/dev/null | tail -1 | sed 's/.*frames=//' || true)
    m=$(rg -o "A5q-shot-meta:[^\\n]*xfb=[0-9]+" "$OUT/run.log" 2>/dev/null | tail -1 | sed -n 's/.*xfb=\([0-9]*\).*/\1/p' || true)
    echo "t=${SECONDS} frames=${f:-?} meta=${m:-?}"
    if [[ -n "${f:-}" ]] && (( f >= MIN_XFB )); then result=ok_frames; break; fi
    if [[ -n "${m:-}" ]] && (( m >= MIN_XFB )); then result=ok_meta; break; fi
    sleep 10
  done
  echo "RESULT=$result frames=${f:-?} meta=${m:-?}" | tee "$OUT/result.txt"
  if kill -0 "$GPID" 2>/dev/null; then
    kill "$GPID" 2>/dev/null || true
    sleep 2
    kill -9 "$GPID" 2>/dev/null || true
  fi
  wait "$GPID" 2>/dev/null || true
  {
    echo "=== $RUN_ID summary ==="
    rg -n "driver=|stg110|A80:|A100-liveness|watchdog stall|DEVICE_LOST|FATAL" "$OUT/run.log" | tail -50 || true
    rg -n "A5q-shot-meta:.*stg110" "$OUT/run.log" | tail -10 || true
    rg -n "unsup=|a87GxFb|compatApply|a7tAttMiss|A97-present|a87IrSkip" "$OUT/run.log" | tail -15 || true
  } | tee -a "$OUT/result.txt"
  cp -a out/a100_vk_shot_${RUN_ID}_*.bmp out/a100_vk_shot_${RUN_ID}_*.bmp.json out/a100_repro/outdoor/ 2>/dev/null || true
}

for id in r1 r2 r3; do
  echo "===== START $id $(date -Is) ====="
  run_one "$id"
  echo "===== END $id ====="
  head -5 "out/a100_repro/runs/$id/result.txt" || true
done
echo ALL_OUTDOOR_DONE
