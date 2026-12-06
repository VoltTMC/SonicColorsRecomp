#!/usr/bin/env bash
# A122: BP empty Flush skip baseline vs after (matched TR1).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
NAND="${SCR_NAND:-out/test_nand}"
TIMEOUT_S="${SCR_A122_TIMEOUT:-90}"
SCRIPT="${SCR_A122_INPUT:-tools/a5q_tr1_enter.txt}"
MODE="${1:-}"
OUT_ROOT="${SCR_A122_OUT:-out/a122_repro}"
RUN_ID="${SCR_A122_RUN:-}"
BIN="${SCR_A122_BIN:-./out/SonicColorsRecomp}"
common=(
  "$BIN"
  --skip-launcher --scale 1 --no-vsync
  --nand "$NAND" --mute --renderer vulkan
  --input-script "$SCRIPT"
  --shots 10 --shots-start 1800
)
prof=(SCR_A5A_PROF=1 SCR_A5B_PROF=1 SCR_A5C_BP_PROFILE=1 SCR_A7Z_NO_OVERLAY=1
      SCR_A103_BP_PROFILE=1 SCR_A104_BP_DISPATCH=0 SCR_A4M_PROF=1 SCR_A4N_PROF=1)
stack=(
  SCR_A121_VK_TEXTURE_OPT=1 SCR_A120_VK_DESCRIPTOR_OPT=1 SCR_A119_VK_EXEC_OPT=1
  SCR_A118_MATERIAL_SEAL_OPT=1 SCR_A117_PACKET_COPY_OPT=1 SCR_A116_RETAIN_REUSE=1
  SCR_A115_SEAL_OPT=1 SCR_A114_MAT_SLOT_FAST=1 SCR_A113_ASM_REUSE=1 SCR_A112_MAT_MISS_REUSE=1
  SCR_A111_PIPE_SEAL_REUSE=1 SCR_A110_MAT_SEAL_REUSE=1 SCR_A109_XF_SEAL_REUSE=1
  SCR_A108_XF_IMM_FIFO_BE_FUSE=1 SCR_A107_XF_IMM_IDENTICAL_SKIP=1 SCR_A106_EFB_DEST_HASH_SKIP=1
  SCR_A104_XF_IMM_FLUSH_SKIP=1 SCR_A103_BP_FASTPATH=1 SCR_A102_MAT_REUSE=1 SCR_A5F_DEFERRED_BP=0
  SCR_A5L_VULKAN_DRAW_OPT=1 SCR_A5M_GEOM_STREAM=1 SCR_A5N_XF_UPLOAD=1 SCR_A5O_SHADER_PIPE=1
)
run_one() {
  local tag="$1"; shift
  if [[ -n "$RUN_ID" ]]; then tag="${tag}_r${RUN_ID}"; fi
  local dest="${OUT_ROOT}/${tag}"
  mkdir -p "$dest"
  rm -f out/a122_vk_shot_*.bmp "${dest}/"*.bmp
  set +e
  timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_VK_SHOT_PREFIX=out/a122_vk_shot \
    "$@" "${common[@]}" | tee "${dest}/run.log"
  set -e
  cp -f out/a122_vk_shot_*.bmp "$dest/" 2>/dev/null || true
  rg -n "A122-|A121-|A120-|A104-present:|A5e-present:|A5k-|A103-present:|unsup=|A100-stall|DEVICE_LOST|a7tAttMiss|a87GxFb|a87IrSkip|compatApply" \
    "${dest}/run.log" | tail -360 || true
}
case "$MODE" in
  baseline) run_one baseline "${prof[@]}" "${stack[@]}" SCR_A122_BP_EMPTY_FLUSH_SKIP=0 ;;
  after)    run_one after    "${prof[@]}" "${stack[@]}" SCR_A122_BP_EMPTY_FLUSH_SKIP=1 ;;
  compare)
    python3 - <<'PY'
from pathlib import Path
import re, os
root=Path(os.environ.get('SCR_A122_OUT','out/a122_repro'))
target=int(os.environ.get('SCR_A122_MATCH_FIFO','80000000'))
for p in sorted(root.iterdir()):
    log=p/'run.log'
    if not log.exists() or not p.is_dir(): continue
    best=None
    lines=log.read_text(errors='ignore').splitlines()
    for i,ln in enumerate(lines):
        if 'A5e-present:' in ln:
            m=re.search(r'fifoIn=(\d+)', ln)
            if m:
                row=(abs(int(m.group(1))-target), int(m.group(1)), i)
                if best is None or row[0] < best[0]: best=row
    near={}
    if best:
        for ln in lines[max(0,best[2]-5):best[2]+140]:
            for key in ('A122-present:','A104-present:','A5e-present:','A5k-present:','A121-present:',
                        'A120-present:','A109-present:','A103-present:'):
                if key in ln and key not in near: near[key]=ln
                elif key in ln and 'bpEmptyFlush' in ln: near['A122-present:']=ln
                elif key in ln and 'bpFlushMs' in ln: near['A104-bp:']=ln
    print(p.name, best[:2] if best else None)
    for k,v in near.items():
        print(' ', k, v[-440:])
PY
    ;;
  *) echo "usage: $0 baseline|after|compare" >&2; exit 2 ;;
esac
