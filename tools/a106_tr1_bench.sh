#!/usr/bin/env bash
# A106: EFB dest-RAM fingerprint skip — baseline (hash on) vs after (default skip).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
NAND="${SCR_NAND:-out/test_nand}"
TIMEOUT_S="${SCR_A106_TIMEOUT:-90}"
SCRIPT="${SCR_A106_INPUT:-tools/a5q_tr1_enter.txt}"
MODE="${1:-}"
OUT_ROOT="${SCR_A106_OUT:-out/a106_repro}"
RUN_ID="${SCR_A106_RUN:-}"
BIN="${SCR_A106_BIN:-./out/SonicColorsRecomp}"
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
  rm -f out/a106_vk_shot_*.bmp "${dest}/"*.bmp
  set +e
  timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_VK_SHOT_PREFIX=out/a106_vk_shot \
    "$@" "${common[@]}" | tee "${dest}/run.log"
  set -e
  cp -f out/a106_vk_shot_*.bmp "$dest/" 2>/dev/null || true
  rg -n "A106-|A104-|A103-|A97-|A5e-present:|unique_xfb|unsup=|A100-stall|watchdog stall|DEVICE_LOST|A104-copy" "${dest}/run.log" | tail -180 || true
}
case "$MODE" in
  baseline) run_one baseline "${prof[@]}" SCR_A106_EFB_DEST_HASH_SKIP=0 SCR_A104_XF_IMM_FLUSH_SKIP=1 SCR_A103_BP_FASTPATH=1 SCR_A102_MAT_REUSE=1 SCR_A5F_DEFERRED_BP=0 ;;
  after)    run_one after    "${prof[@]}" SCR_A106_EFB_DEST_HASH_SKIP=1 SCR_A104_XF_IMM_FLUSH_SKIP=1 SCR_A103_BP_FASTPATH=1 SCR_A102_MAT_REUSE=1 SCR_A5F_DEFERRED_BP=0 ;;
  compare)
    python3 - <<'PY'
from pathlib import Path
import re, os
root=Path(os.environ.get('SCR_A106_OUT','out/a106_repro'))
target=int(os.environ.get('SCR_A106_MATCH_FIFO','80000000'))
for p in sorted(root.iterdir()):
    log=p/'run.log'
    if not log.exists() or not p.is_dir(): continue
    best=None; a104bp=None; copy=None
    for ln in log.read_text(errors='ignore').splitlines():
        if 'A5e-present:' in ln:
            m=re.search(r'fifoIn=(\d+).*topDecodeMs=([0-9.]+).*xfImm=([0-9.]+).*bp=([0-9.]+).*draw=([0-9.]+)', ln)
            if m:
                # groups: fifo, top, xfImm, bp, draw
                row=(abs(int(m.group(1))-target), int(m.group(1)), float(m.group(2)), float(m.group(4)), float(m.group(5)), float(m.group(3)))
                if best is None or row[0] < best[0]: best=row
        if 'bpDispatchCmds=' in ln and 'bpHandlerMs=' in ln: a104bp=ln
        if 'A104-copy-present:' in ln or 'A106-copy-present:' in ln: copy=ln
    print(p.name, best)
    if a104bp: print(' ', a104bp[-200:])
    if copy: print(' ', copy[-200:])
PY
    ;;
  *) echo "usage: $0 baseline|after|compare" >&2; exit 2 ;;
esac
