#!/usr/bin/env bash
# A101: short outdoor TR1 capture for visual/liveness evidence (not FPS claim).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
RUN_ID="${1:-r1}"
MIN_XFB="${2:-3000}"
OUT="out/a101_repro/outdoor/${RUN_ID}"
SCRIPT="${SCR_A101_SCRIPT:-tools/a5q_tr1_enter.txt}"
mkdir -p "$OUT"
rm -f out/a101_vk_outdoor_${RUN_ID}_*.bmp 2>/dev/null || true
: > "$OUT/run.log"

NAND="out/a101_repro/nand_${RUN_ID}"
rm -rf "$NAND"
mkdir -p "$NAND"
[[ -d out/test_nand ]] && cp -a out/test_nand/. "$NAND/" || true

tools/run_nvidia_clean.sh env \
  SCR_VK_DEVICE=3080 \
  SCR_VK_SHOT_PREFIX="out/a101_vk_outdoor_${RUN_ID}" \
  SCR_A5Q_SCRIPT_BY_XFB=1 \
  SCR_SHOTS_FULL=1 \
  SCR_A5A_PROF=1 \
  SCR_A7Z_NO_OVERLAY=1 \
  ./out/SonicColorsRecomp --skip-launcher --scale 1 --no-vsync --mute \
  --nand "$NAND" --input-script "$SCRIPT" \
  --shots 40 --shots-start 1800 --renderer vulkan \
  > "$OUT/run.log" 2>&1 &
GPID=$!
echo "GPID=$GPID RUN=$RUN_ID MIN_XFB=$MIN_XFB" | tee "$OUT/cmd.txt"

deadline=$((SECONDS + 400))
result=timeout
while (( SECONDS < deadline )); do
  if ! kill -0 "$GPID" 2>/dev/null; then result=exited; break; fi
  if rg -q "A100-stall:|A80: watchdog stall" "$OUT/run.log" 2>/dev/null; then result=stall; break; fi
  xfb=$(rg -o "xfb=([0-9]+)" -r '$1' "$OUT/run.log" 2>/dev/null | tail -1 || true)
  if [[ -n "${xfb:-}" ]] && (( xfb >= MIN_XFB )); then result=ok_frames; break; fi
  sleep 2
done
kill "$GPID" 2>/dev/null || true
wait "$GPID" 2>/dev/null || true
cp -f out/a101_vk_outdoor_${RUN_ID}_*.bmp "$OUT/" 2>/dev/null || true
cp -f out/a101_vk_outdoor_${RUN_ID}_*.bmp.json "$OUT/" 2>/dev/null || true
echo "RESULT=$result" | tee -a "$OUT/cmd.txt"
rg -n "A5a/A101|A5e-present:|unique_xfb|unsup=|a7tAttMiss|a87GxFb|A81|A100-stall|DEVICE_LOST" \
  "$OUT/run.log" | tail -40 || true
