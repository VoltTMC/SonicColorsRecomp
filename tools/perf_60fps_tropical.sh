#!/usr/bin/env bash
# Tropical Resort Act 1 — continuous 60 FPS acceptance harness.
# Uses real gameplay (input script). Records host unique_xfb / present separately from guest VI.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
NAND="${SCR_NAND:-out/test_nand}"
TIMEOUT_S="${SCR_PERF60_TIMEOUT:-360}"   # ≥5 min measured + warm-up headroom
SCRIPT="${SCR_PERF60_INPUT:-tools/a5q_tr1_enter.txt}"
OUT_ROOT="${SCR_PERF60_OUT:-out/perf_60fps_tropical}"
RUN_ID="${SCR_PERF60_RUN:-1}"
BIN="${SCR_PERF60_BIN:-./out/SonicColorsRecomp}"
dest="${OUT_ROOT}/run_${RUN_ID}"
mkdir -p "$dest"
rm -f out/perf60_vk_shot_*.bmp "${dest}/"*.bmp
common=(
  "$BIN" --skip-launcher --scale 1 --no-vsync
  --nand "$NAND" --mute --renderer vulkan
  --input-script "$SCRIPT"
  --shots 12 --shots-start 1800
)
# Normal runtime defaults (all proven opts on). Do not enable guest-60 hacks.
prof=(SCR_A5A_PROF=1 SCR_A5B_PROF=1 SCR_A7Z_NO_OVERLAY=1 SCR_A4M_PROF=1 SCR_A4N_PROF=1)
echo "perf60 run_${RUN_ID} timeout=${TIMEOUT_S}s → ${dest}"
set +e
timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_VK_SHOT_PREFIX=out/perf60_vk_shot \
  "${prof[@]}" "${common[@]}" | tee "${dest}/run.log"
set -e
cp -f out/perf60_vk_shot_*.bmp "$dest/" 2>/dev/null || true
python3 - <<PY
from pathlib import Path
import re, statistics as stats
dest=Path("${dest}")
lines=(dest/"run.log").read_text(errors="ignore").splitlines()
xs=[]
for ln in lines:
    if "status:" in ln and "unique_xfb" in ln:
        m=re.search(r"unique_xfb ([0-9.]+).*unique_frames_presented ([0-9.]+).*guest_vi_hz ([0-9.]+).*draws/xfb ([0-9]+)", ln)
        if m:
            xs.append((float(m.group(1)), float(m.group(2)), float(m.group(3)), int(m.group(4))))
# Drop early title samples (<20 draws/xfb often boot/menu)
game=[t for t in xs if t[3]>=200]
out=dest/"SUMMARY.txt"
with out.open("w") as f:
    f.write(f"samples_total={len(xs)} gameplay_samples={len(game)}\\n")
    if game:
        u=[t[0] for t in game]
        f.write(f"unique_xfb mean={stats.mean(u):.2f} median={stats.median(u):.2f} min={min(u):.2f}\\n")
        f.write(f"guest_vi mean={stats.mean(t[2] for t in game):.2f}\\n")
        f.write("NOTE: acceptance requires avg>=60, 1%low>=60, p99 frame<=16.67ms, 5+ min, 3 runs.\\n")
        f.write("Current harness reports unique_xfb from status lines; extend with frame-time histogram when available.\\n")
    for t in game[-8:]:
        f.write(f"  xfb={t[0]} presented={t[1]} vi={t[2]} draws/xfb={t[3]}\\n")
print(out.read_text())
PY
rg -n "A123-|A122-|unique_xfb|unsup=|DEVICE_LOST|A100-stall|a7tAttMiss|a87GxFb" "${dest}/run.log" | tail -80 || true
