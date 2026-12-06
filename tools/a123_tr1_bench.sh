#!/usr/bin/env bash
# A123: XF ring 16MiB (baseline) vs 64MiB (after) on TR1.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
NAND="${SCR_NAND:-out/test_nand}"
TIMEOUT_S="${SCR_A123_TIMEOUT:-90}"
SCRIPT="${SCR_A123_INPUT:-tools/a5q_tr1_enter.txt}"
MODE="${1:-}"
OUT_ROOT="${SCR_A123_OUT:-out/a123_repro}"
RUN_ID="${SCR_A123_RUN:-}"
BIN="${SCR_A123_BIN:-./out/SonicColorsRecomp}"
common=(
  "$BIN"
  --skip-launcher --scale 1 --no-vsync
  --nand "$NAND" --mute --renderer vulkan
  --input-script "$SCRIPT"
  --shots 10 --shots-start 1800
)
prof=(SCR_A5A_PROF=1 SCR_A5B_PROF=1 SCR_A5C_BP_PROFILE=1 SCR_A7Z_NO_OVERLAY=1
      SCR_A103_BP_PROFILE=1 SCR_A4M_PROF=1 SCR_A4N_PROF=1)
stack=(
  SCR_A122_BP_EMPTY_FLUSH_SKIP=1 SCR_A121_VK_TEXTURE_OPT=1 SCR_A120_VK_DESCRIPTOR_OPT=1
  SCR_A119_VK_EXEC_OPT=1 SCR_A118_MATERIAL_SEAL_OPT=1 SCR_A117_PACKET_COPY_OPT=1
  SCR_A116_RETAIN_REUSE=1 SCR_A115_SEAL_OPT=1 SCR_A114_MAT_SLOT_FAST=1 SCR_A113_ASM_REUSE=1
  SCR_A112_MAT_MISS_REUSE=1 SCR_A111_PIPE_SEAL_REUSE=1 SCR_A110_MAT_SEAL_REUSE=1
  SCR_A109_XF_SEAL_REUSE=1 SCR_A108_XF_IMM_FIFO_BE_FUSE=1 SCR_A107_XF_IMM_IDENTICAL_SKIP=1
  SCR_A106_EFB_DEST_HASH_SKIP=1 SCR_A104_XF_IMM_FLUSH_SKIP=1 SCR_A103_BP_FASTPATH=1
  SCR_A102_MAT_REUSE=1 SCR_A5F_DEFERRED_BP=0
  SCR_A5L_VULKAN_DRAW_OPT=1 SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT=1 SCR_A5N_VULKAN_XF_UPLOAD_OPT=1
  SCR_A5O_VULKAN_SHADER_PIPE_OPT=1
)
run_one() {
  local tag="$1"; shift
  if [[ -n "$RUN_ID" ]]; then tag="${tag}_r${RUN_ID}"; fi
  local dest="${OUT_ROOT}/${tag}"
  mkdir -p "$dest"
  rm -f out/a123_vk_shot_*.bmp "${dest}/"*.bmp
  set +e
  timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_VK_SHOT_PREFIX=out/a123_vk_shot \
    "$@" "${common[@]}" | tee "${dest}/run.log"
  set -e
  cp -f out/a123_vk_shot_*.bmp "$dest/" 2>/dev/null || true
  rg -n "A123-|A5m-present:|A5n-present:|A5l-present:|unique_xfb|flushXf|A122-|unsup=|DEVICE_LOST|A100-stall" \
    "${dest}/run.log" | tail -400 || true
}
case "$MODE" in
  baseline) run_one baseline "${prof[@]}" "${stack[@]}" SCR_A123_XF_RING=0 ;;
  after)    run_one after    "${prof[@]}" "${stack[@]}" SCR_A123_XF_RING=1 ;;
  compare)
    python3 - <<'PY'
from pathlib import Path
import re, os
root=Path(os.environ.get('SCR_A123_OUT','out/a123_repro'))
for p in sorted(root.iterdir()):
    log=p/'run.log'
    if not log.exists() or not p.is_dir(): continue
    text=log.read_text(errors='ignore')
    def last(pat):
        ms=list(re.finditer(pat, text))
        return ms[-1].group(0) if ms else None
    print(p.name)
    for pat in (r'A123-present:[^\n]+', r'A5m-present:[^\n]+', r'A5n-present:[^\n]+',
                r'status:.*unique_xfb [0-9.]+.*draws/xfb [0-9]+'):
        v=last(pat)
        if v: print(' ', v[-420:])
PY
    ;;
  *) echo "usage: $0 baseline|after|compare" >&2; exit 2 ;;
esac
