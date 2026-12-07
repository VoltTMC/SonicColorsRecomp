# A140: nested CPU sticky opt off vs on. A135–A139 stay on; chunk 256.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
NAND="${SCR_NAND:-out/test_nand}"
TIMEOUT_S="${SCR_A140_TIMEOUT:-90}"
SCRIPT="${SCR_A140_INPUT:-tools/a5q_tr1_enter.txt}"
MODE="${1:-}"
OUT_ROOT="${SCR_A140_OUT:-out/a140_repro}"
RUN_ID="${SCR_A140_RUN:-}"
BIN="${SCR_A140_BIN:-./out/SonicColorsRecomp}"
common=(
  "$BIN" --skip-launcher --scale 1 --no-vsync
  --nand "$NAND" --mute --renderer vulkan
  --input-script "$SCRIPT"
  --shots 10 --shots-start 1800
)
prof=(SCR_A5A_PROF=1 SCR_A5B_PROF=1 SCR_A7Z_NO_OVERLAY=1 SCR_A4M_PROF=1 SCR_A4N_PROF=1)
stack=(
  SCR_A139_NESTED_DRAW_OPT=1 SCR_A138_EFB_PRESENT_OPT=1 SCR_A137_TEV_ONBP_FAST=1
  SCR_A136_EARLY_DRAW_SUBMIT=1 SCR_A135_PRESENT_WAIT_DEFER=1 SCR_A134_TEV_IDENT_SKIP=1
  SCR_A133_BP_ONBP_SKIP=1 SCR_A132_GEOM_BASE_BIND=1 SCR_A131_GEOM_MEMCPY=1
  SCR_A130_XF_DIRTY_PATCH=1 SCR_A128_DESC_PARAM_GEN_STICKY=1 SCR_A125_XF_DYNAMIC_SSBO=1
  SCR_A124_PRESENT_CHAIN=1 SCR_A123_XF_RING=1 SCR_A122_BP_EMPTY_FLUSH_SKIP=1
  SCR_A5F_DEFERRED_BP=0 SCR_A5L_VULKAN_DRAW_OPT=1 SCR_A4N_PRESENT_ASYNC=0
)
run_one() {
  local tag="$1"; shift
  if [[ -n "$RUN_ID" ]]; then tag="${tag}_r${RUN_ID}"; fi
  local dest="${OUT_ROOT}/${tag}"
  mkdir -p "$dest"
  rm -f out/a140_vk_shot_*.bmp "${dest}/"*.bmp
  set +e
  timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_VK_SHOT_PREFIX=out/a140_vk_shot \
    "$@" "${common[@]}" | tee "${dest}/run.log"
  set -e
  cp -f out/a140_vk_shot_*.bmp "$dest/" 2>/dev/null || true
  rg -n "A140-|A139-|A138-|A137-|A136-present:|A135-present:|A5e-present:|A5k-present:|A104-present: bpDispatch|unique_xfb|DEVICE_LOST|nestDecode|topDecode|drawFlush|bpFlush" \
    "${dest}/run.log" | tail -400 || true
}
case "$MODE" in
  baseline) run_one baseline "${prof[@]}" "${stack[@]}" SCR_A140_NESTED_CPU_OPT=0 ;;
  after)    run_one after    "${prof[@]}" "${stack[@]}" SCR_A140_NESTED_CPU_OPT=1 ;;
  compare)
    python3 - <<'PY'
from pathlib import Path
import re, os
root=Path(os.environ.get('SCR_A140_OUT','out/a140_repro'))
for p in sorted(root.iterdir()):
    log=p/'run.log'
    if not log.exists() or not p.is_dir(): continue
    if 'softlock' in p.name or 'profile' in p.name or 'smoke' in p.name: continue
    text=log.read_text(errors='ignore')
    def last(pat):
        ms=list(re.finditer(pat, text))
        return ms[-1].group(0) if ms else None
    print(p.name)
    for pat in (r'A140-[^\n]+', r'A139-present:[^\n]+', r'A138-present:[^\n]+',
                r'A136-present:[^\n]+', r'A5e-present:[^\n]+', r'A5k-present:[^\n]+',
                r'A104-present: bpDispatchCmds=[^\n]+',
                r'status:.*unique_xfb [0-9.]+.*draws/xfb [0-9]+',
                r'DEVICE_LOST'):
        v=last(pat)
        if v: print(' ', v[-500:])
PY
    ;;
  *) echo "usage: $0 baseline|after|compare" >&2; exit 2 ;;
esac
