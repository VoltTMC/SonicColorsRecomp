#!/usr/bin/env bash
# A111: Pipeline seal reuse — baseline (reuse off) vs after (default-on).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
NAND="${SCR_NAND:-out/test_nand}"
TIMEOUT_S="${SCR_A111_TIMEOUT:-90}"
SCRIPT="${SCR_A111_INPUT:-tools/a5q_tr1_enter.txt}"
MODE="${1:-}"
OUT_ROOT="${SCR_A111_OUT:-out/a111_repro}"
RUN_ID="${SCR_A111_RUN:-}"
BIN="${SCR_A111_BIN:-./out/SonicColorsRecomp}"
common=(
  "$BIN"
  --skip-launcher --scale 1 --no-vsync
  --nand "$NAND" --mute --renderer vulkan
  --input-script "$SCRIPT"
  --shots 10 --shots-start 1800
)
prof=(SCR_A5A_PROF=1 SCR_A5B_PROF=1 SCR_A5C_BP_PROFILE=1 SCR_A7Z_NO_OVERLAY=1 SCR_A103_BP_PROFILE=1 SCR_A104_BP_DISPATCH=0)
run_one() {
  local tag="$1"; shift
  if [[ -n "$RUN_ID" ]]; then tag="${tag}_r${RUN_ID}"; fi
  local dest="${OUT_ROOT}/${tag}"
  mkdir -p "$dest"
  rm -f out/a111_vk_shot_*.bmp "${dest}/"*.bmp
  set +e
  timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_VK_SHOT_PREFIX=out/a111_vk_shot \
    "$@" "${common[@]}" | tee "${dest}/run.log"
  set -e
  cp -f out/a111_vk_shot_*.bmp "$dest/" 2>/dev/null || true
  rg -n "A111-|A110-|A109-|A108-|A107-|A106-|A104-|A5e-present:|A5k-|opcode=10|unique_xfb|unsup=|A100-stall|DEVICE_LOST|a7tAttMiss|a87GxFb|a87IrSkip|compatApply|a7kPipe" "${dest}/run.log" | tail -240 || true
}
case "$MODE" in
  baseline) run_one baseline "${prof[@]}" SCR_A111_PIPE_SEAL_REUSE=0 SCR_A110_MAT_SEAL_REUSE=1 SCR_A109_XF_SEAL_REUSE=1 SCR_A108_XF_IMM_FIFO_BE_FUSE=1 SCR_A107_XF_IMM_IDENTICAL_SKIP=1 SCR_A106_EFB_DEST_HASH_SKIP=1 SCR_A104_XF_IMM_FLUSH_SKIP=1 SCR_A103_BP_FASTPATH=1 SCR_A102_MAT_REUSE=1 SCR_A5F_DEFERRED_BP=0 ;;
  after)    run_one after    "${prof[@]}" SCR_A111_PIPE_SEAL_REUSE=1 SCR_A110_MAT_SEAL_REUSE=1 SCR_A109_XF_SEAL_REUSE=1 SCR_A108_XF_IMM_FIFO_BE_FUSE=1 SCR_A107_XF_IMM_IDENTICAL_SKIP=1 SCR_A106_EFB_DEST_HASH_SKIP=1 SCR_A104_XF_IMM_FLUSH_SKIP=1 SCR_A103_BP_FASTPATH=1 SCR_A102_MAT_REUSE=1 SCR_A5F_DEFERRED_BP=0 ;;
  compare)
    python3 - <<'PY'
from pathlib import Path
import re, os
root=Path(os.environ.get('SCR_A111_OUT','out/a111_repro'))
target=int(os.environ.get('SCR_A111_MATCH_FIFO','80000000'))
for p in sorted(root.iterdir()):
    log=p/'run.log'
    if not log.exists() or not p.is_dir(): continue
    best=None; a111=None; a110=None; a109=None
    lines=log.read_text(errors='ignore').splitlines()
    for i,ln in enumerate(lines):
        if 'A5e-present:' in ln:
            m=re.search(r'fifoIn=(\d+).*topDecodeMs=([0-9.]+).*xfImm=([0-9.]+).*bp=([0-9.]+).*draw=([0-9.]+)', ln)
            if m:
                row=(abs(int(m.group(1))-target), int(m.group(1)), float(m.group(2)), float(m.group(3)), float(m.group(4)), float(m.group(5)), i)
                if best is None or row[0] < best[0]: best=row
    near={}
    if best:
        for ln in lines[max(0,best[6]-5):best[6]+20]:
            for key in ('A111-present:','A110-present:','A109-present:','A5k-present:'):
                if key in ln: near[key]=ln
    print(p.name, best[:6] if best else None)
    for k,v in near.items():
        print(' ', k, v[-280:])
PY
    ;;
  *) echo "usage: $0 baseline|after|compare" >&2; exit 2 ;;
esac
