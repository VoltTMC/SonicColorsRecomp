#!/usr/bin/env bash
# A108: Imm XF FIFO BE fuse — baseline (fuse off) vs after (default-on).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
NAND="${SCR_NAND:-out/test_nand}"
TIMEOUT_S="${SCR_A108_TIMEOUT:-90}"
SCRIPT="${SCR_A108_INPUT:-tools/a5q_tr1_enter.txt}"
MODE="${1:-}"
OUT_ROOT="${SCR_A108_OUT:-out/a108_repro}"
RUN_ID="${SCR_A108_RUN:-}"
BIN="${SCR_A108_BIN:-./out/SonicColorsRecomp}"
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
  rm -f out/a108_vk_shot_*.bmp "${dest}/"*.bmp
  set +e
  timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_VK_SHOT_PREFIX=out/a108_vk_shot \
    "$@" "${common[@]}" | tee "${dest}/run.log"
  set -e
  cp -f out/a108_vk_shot_*.bmp "$dest/" 2>/dev/null || true
  rg -n "A108-|A107-|A106-|A104-|A5e-present:|opcode=10|unique_xfb|unsup=|A100-stall|DEVICE_LOST" "${dest}/run.log" | tail -200 || true
}
case "$MODE" in
  baseline) run_one baseline "${prof[@]}" SCR_A108_XF_IMM_FIFO_BE_FUSE=0 SCR_A107_XF_IMM_IDENTICAL_SKIP=1 SCR_A106_EFB_DEST_HASH_SKIP=1 SCR_A104_XF_IMM_FLUSH_SKIP=1 SCR_A103_BP_FASTPATH=1 SCR_A102_MAT_REUSE=1 SCR_A5F_DEFERRED_BP=0 ;;
  after)    run_one after    "${prof[@]}" SCR_A108_XF_IMM_FIFO_BE_FUSE=1 SCR_A107_XF_IMM_IDENTICAL_SKIP=1 SCR_A106_EFB_DEST_HASH_SKIP=1 SCR_A104_XF_IMM_FLUSH_SKIP=1 SCR_A103_BP_FASTPATH=1 SCR_A102_MAT_REUSE=1 SCR_A5F_DEFERRED_BP=0 ;;
  compare)
    python3 - <<'PY'
from pathlib import Path
import re, os
root=Path(os.environ.get('SCR_A108_OUT','out/a108_repro'))
target=int(os.environ.get('SCR_A108_MATCH_FIFO','80000000'))
for p in sorted(root.iterdir()):
    log=p/'run.log'
    if not log.exists() or not p.is_dir(): continue
    best=None; a108=None; a107=None; op10=None
    for ln in log.read_text(errors='ignore').splitlines():
        if 'A5e-present:' in ln:
            m=re.search(r'fifoIn=(\d+).*topDecodeMs=([0-9.]+).*xfImm=([0-9.]+).*bp=([0-9.]+).*draw=([0-9.]+)', ln)
            if m:
                row=(abs(int(m.group(1))-target), int(m.group(1)), float(m.group(2)), float(m.group(3)), float(m.group(4)), float(m.group(5)))
                if best is None or row[0] < best[0]: best=row
        if 'A108-' in ln and 'fused=' in ln: a108=ln
        if 'A107-' in ln and 'xfImmApply=' in ln: a107=ln
        if 'opcode=10 ' in ln and 'inclMs=' in ln: op10=ln
    print(p.name, best)
    if a108: print(' ', a108[-220:])
    if a107: print(' ', a107[-160:])
    if op10: print(' ', op10[-140:])
PY
    ;;
  *) echo "usage: $0 baseline|after|compare" >&2; exit 2 ;;
esac
