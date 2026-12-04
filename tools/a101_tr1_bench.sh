#!/usr/bin/env bash
# A101: matched TR1 GX submission profile — process-defaults vs A5a–A5e forced off/on.
# Usage:
#   tools/a101_tr1_bench.sh baseline|candidate|defaults|compare
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
NAND="${SCR_NAND:-out/test_nand}"
TIMEOUT_S="${SCR_A101_TIMEOUT:-90}"
SCRIPT="${SCR_A101_INPUT:-tools/a5q_tr1_enter.txt}"
MODE="${1:-}"
OUT_ROOT="${SCR_A101_OUT:-out/a101_repro}"

common=(
  ./out/SonicColorsRecomp
  --skip-launcher --scale 1 --no-vsync
  --nand "$NAND" --mute --renderer vulkan
  --input-script "$SCRIPT"
  --shots 10 --shots-start 1800
)

# Low-overhead GX stage counters (no spam); A7Z keeps overlay off for clean outdoor later.
prof=(
  SCR_A5A_PROF=1 SCR_A5B_PROF=1 SCR_A5C_BP_PROFILE=1
  SCR_A4N_PROF=1
  SCR_A7Z_NO_OVERLAY=1
)

run_one() {
  local tag="$1"
  shift
  local dest="${OUT_ROOT}/${tag}"
  mkdir -p "$dest"
  rm -f out/a101_vk_shot_*.bmp "${dest}/"*.bmp
  set +e
  timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 \
    SCR_VK_SHOT_PREFIX=out/a101_vk_shot "$@" \
    "${common[@]}" | tee "${dest}/run.log"
  set -e
  cp -f out/a101_vk_shot_*.bmp "$dest/" 2>/dev/null || true
  rg -n "A5e-present:|A5a-present:|A5l:|A5n:|unique_xfb|unsup=|a7tAttMiss|a87GxFb|DEVICE_LOST|A81" \
    "${dest}/run.log" | tail -80 || true
}

case "$MODE" in
  baseline)
    # Pre-A101 process defaults: A5a–A5e OFF (env=0), A5g–A5k / A5l–A5p remain default-on.
    run_one baseline "${prof[@]}" \
      SCR_A5A_DIRECT=0 SCR_A5C_DIRECT_BP=0 SCR_A5D_DIRECT_HOT=0 SCR_A5D_DIRECT_KSEL=0 \
      SCR_A5E_DIRECT_TEXOBJ=0
    ;;
  candidate)
    # Same as post-A101 defaults: A5a–A5e ON.
    run_one candidate "${prof[@]}" \
      SCR_A5A_DIRECT=1 SCR_A5C_DIRECT_BP=1 SCR_A5D_DIRECT_HOT=1 SCR_A5D_DIRECT_KSEL=1 \
      SCR_A5E_DIRECT_TEXOBJ=1
    ;;
  defaults)
    # After code flip: no A5a–A5e env — exercise process defaults.
    run_one after "${prof[@]}"
    ;;
  compare)
    python3 - <<'PY'
from pathlib import Path
import re, os
root = Path(os.environ.get('SCR_A101_OUT', 'out/a101_repro'))
target = 80_000_000

def nearest(tag):
    log = root / tag / 'run.log'
    if not log.exists():
        log = root / ('after' if tag == 'defaults' else tag) / 'run.log'
    if not log.exists():
        print(tag, 'missing'); return
    text = log.read_text(errors='ignore')
    best = None
    for ln in text.splitlines():
        if 'fifoIn=' not in ln or 'topDecodeMs=' not in ln:
            continue
        def g(k):
            m = re.search(rf'{k}=([0-9.]+)', ln)
            return float(m.group(1)) if m else None
        fi = g('fifoIn')
        if fi is None:
            continue
        row = {
            'fifoIn': fi,
            'topDecodeMs': g('topDecodeMs'),
            'gatherMs': g('gatherMs'),
            'typedMs': g('typedMs'),
            'xfImm': g('xfImm'),
            'xfIdx': g('xfIdx'),
            'bpMs': None,
            'drawMs': g('draw'),
            'avoided': g('avoided'),
            'directXf': g('directXf'),
            'directBp': g('directBp'),
            'bpLoads': g('bp'),
            'bpNop': g('bpNop'),
        }
        # catMs bp= is after 'catMs'
        m = re.search(r'catMs.*?bp=([0-9.]+).*?draw=([0-9.]+)', ln)
        if m:
            row['bpMs'] = float(m.group(1))
            row['drawMs'] = float(m.group(2))
        dist = abs(fi - target)
        if best is None or dist < best[0]:
            best = (dist, row, ln[-240:])
    if not best:
        print(tag, 'no A5e-present rows'); return
    r = best[1]
    print(f"{tag}: fifoIn={r['fifoIn']:.0f} topDecodeMs={r['topDecodeMs']} "
          f"bpMs={r['bpMs']} xfImm={r['xfImm']} xfIdx={r['xfIdx']} drawMs={r['drawMs']} "
          f"gatherMs={r['gatherMs']} typedMs={r['typedMs']} avoided={r['avoided']} "
          f"directXf={r['directXf']} directBp={r['directBp']} bpNop={r['bpNop']}")

for t in ('baseline', 'candidate', 'after', 'defaults'):
    nearest(t)
PY
    ;;
  *)
    echo "usage: $0 baseline|candidate|defaults|compare" >&2
    exit 2
    ;;
esac
