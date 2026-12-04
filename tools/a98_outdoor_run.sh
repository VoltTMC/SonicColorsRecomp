#!/usr/bin/env bash
# A98: XFB-paced TR1 outdoor run; stop at ≥min XFB or watchdog stall.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
RUN_ID="${1:-r1}"
MIN_XFB="${2:-10000}"
OUT="out/a98_repro/runs/${RUN_ID}"
SCRIPT="${SCR_A98_SCRIPT:-tools/a5q_tr1_enter.txt}"
mkdir -p "$OUT"
rm -f out/a98_vk_shot_${RUN_ID}_*.bmp out/a98_vk_shot_${RUN_ID}_*.bmp.json 2>/dev/null || true
: > "$OUT/run.log"

pkill -f './out/SonicColorsRecomp --skip-launcher' 2>/dev/null || true
sleep 2

# Fresh NAND clone avoids save/state corruption from prior abrupt kills.
NAND="out/a98_repro/nand_${RUN_ID}"
rm -rf "$NAND"
mkdir -p "$NAND"
if [[ -d out/test_nand ]]; then
  cp -a out/test_nand/. "$NAND/" 2>/dev/null || true
fi

tools/run_nvidia_clean.sh env \
  SCR_VK_DEVICE=3080 \
  SCR_VK_SHOT_PREFIX="out/a98_vk_shot_${RUN_ID}" \
  SCR_A5Q_SCRIPT_BY_XFB=1 \
  SCR_SHOTS_FULL=1 \
  SCR_A1B_POSE_CAPTURE=0 \
  SCR_A5A_PROF=1 \
  ./out/SonicColorsRecomp --skip-launcher --scale 1 --no-vsync --mute \
  --nand "$NAND" --input-script "$SCRIPT" \
  --shots 300 --shots-start 1800 --renderer vulkan \
  > "$OUT/run.log" 2>&1 &
GPID=$!
echo "GPID=$GPID RUN=$RUN_ID MIN_XFB=$MIN_XFB SCRIPT=$SCRIPT NAND=$NAND" | tee "$OUT/cmd.txt"

deadline=$((SECONDS + 1500))
result=timeout
f=; m=
while (( SECONDS < deadline )); do
  if ! kill -0 "$GPID" 2>/dev/null; then
    result=exited
    break
  fi
  if rg -q "A80: watchdog stall at xfb=" "$OUT/run.log" 2>/dev/null; then
    result=stall
    break
  fi
  f=$(rg -o "vulkan gx: frames=[0-9]+" "$OUT/run.log" 2>/dev/null | tail -1 | sed 's/.*frames=//' || true)
  m=$(rg -o "A5q-shot-meta:[^\\n]*xfb=[0-9]+" "$OUT/run.log" 2>/dev/null | tail -1 | sed -n 's/.*xfb=\([0-9]*\).*/\1/p' || true)
  echo "t=${SECONDS} frames=${f:-?} meta=${m:-?}"
  if [[ -n "${f:-}" ]] && (( f >= MIN_XFB )); then
    result=ok_frames
    break
  fi
  if [[ -n "${m:-}" ]] && (( m >= MIN_XFB )); then
    result=ok_meta
    break
  fi
  sleep 10
done

echo "RESULT=$result frames=${f:-?} meta=${m:-?}" | tee "$OUT/result.txt"
if kill -0 "$GPID" 2>/dev/null; then
  kill "$GPID" 2>/dev/null || true
  sleep 2
  kill -9 "$GPID" 2>/dev/null || true
fi
wait "$GPID" 2>/dev/null || true
pkill -f './out/SonicColorsRecomp --skip-launcher' 2>/dev/null || true
sleep 1

{
  echo "=== $RUN_ID summary ==="
  rg -n "stg110|A80:|A98-liveness|watchdog stall|DEVICE_LOST|FATAL" "$OUT/run.log" | tail -40 || true
  echo "--- last frames ---"
  rg -o "vulkan gx: frames=[0-9]+" "$OUT/run.log" | tail -5 || true
  echo "--- last A97-present ---"
  rg -o "A97-present:.*" "$OUT/run.log" | tail -2 || true
  echo "--- shots ---"
  ls out/a98_vk_shot_${RUN_ID}_*.bmp 2>/dev/null | wc -l
} | tee -a "$OUT/result.txt"

[[ "$result" == ok_frames || "$result" == ok_meta ]]
