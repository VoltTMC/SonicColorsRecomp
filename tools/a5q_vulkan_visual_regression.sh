#!/usr/bin/env bash
# A5q: Vulkan visual correctness regression harness (not a performance bench).
# Usage:
#   tools/a5q_vulkan_visual_regression.sh unopt|d3d11|vulkan|compare|switches
#
# unopt  — Vulkan with all A5F–A5P opts off (correctness baseline)
# d3d11  — D3D11 reference capture (same input script / shot window)
# vulkan — Vulkan with caller-supplied SCR_* (defaults: all A5 opts off)
# compare — MAE / regional blackish between out/a5q_d3d11 and out/a5q_unopt (or SCR_A5Q_LEFT/RIGHT)
# switches — print relevant switch defaults and effective env
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
MODE="${1:-}"
NAND="${SCR_NAND:-out/test_nand}"
TIMEOUT_S="${SCR_A5Q_TIMEOUT:-180}"
SCRIPT="${SCR_A5Q_INPUT:-tools/a4k_tr1_explore.txt}"
SHOTS_EVERY="${SCR_A5Q_SHOTS_EVERY:-30}"
SHOTS_START="${SCR_A5Q_SHOTS_START:-1800}"

if [[ ! -x ./out/SonicColorsRecomp ]]; then
  echo "missing ./out/SonicColorsRecomp" >&2
  exit 1
fi
if [[ "$MODE" != compare && "$MODE" != switches && ! -d "$NAND" ]]; then
  echo "missing NAND $NAND" >&2
  exit 1
fi

common=(
  ./out/SonicColorsRecomp
  --skip-launcher --scale 1 --no-vsync
  --nand "$NAND" --mute
  --input-script "$SCRIPT"
  --shots "$SHOTS_EVERY" --shots-start "$SHOTS_START"
)

# Fully unoptimised A5 path (defaults are already off; force-clear for clarity).
unopt_env=(
  SCR_A5F_DEFERRED_BP=0
  SCR_A5G_DIRECT_INDEXED_XF=0
  SCR_A5H_INDEXED_XF_PLAYBACK=0
  SCR_A5H_DIRECT_INDEXED_XF_EXT=0
  SCR_A5I_INDEXED_XF_APPLY=0
  SCR_A5J_INDEXED_XF_DISPATCH=0
  SCR_A5K_INDEXED_XF_FLUSH_OPT=0
  SCR_A5L_VULKAN_DRAW_OPT=0
  SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT=0
  SCR_A5N_VULKAN_XF_UPLOAD_OPT=0
  SCR_A5O_VULKAN_SHADER_PIPE_OPT=0
  SCR_A5O_VULKAN_GEOMETRY_COPY_OPT=0
  SCR_A5P_VULKAN_SHADER_LOOKUP_OPT=0
  SCR_A5P_VULKAN_PIPELINE_CACHE_OPT=0
  SCR_A4N_DESC_CACHE=0
  SCR_A4N_PRESENT_ASYNC=0
  SCR_A4M_PRESENT_CHAIN=0
  SCR_A4L_EFB_SYNC=0
  SCR_SHOTS_FULL=1
  SCR_A4M_PROF=1
)

run_vk() {
  local tag="$1"; shift
  mkdir -p "out/a5q_${tag}"
  rm -f "out/a5q_${tag}/"*.bmp out/a5q_vk_shot_*.bmp
  set +e
  timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 \
    SCR_VK_SHOT_PREFIX=out/a5q_vk_shot "$@" \
    "${common[@]}" --renderer vulkan | tee "out/a5q_${tag}/run.log"
  local rc=$?
  set -e
  cp -f out/a5q_vk_shot_*.bmp "out/a5q_${tag}/" 2>/dev/null || true
  {
    echo "tag=$tag"
    echo "renderer=vulkan"
    echo "timeout=$TIMEOUT_S"
    echo "script=$SCRIPT"
    echo "shots_every=$SHOTS_EVERY shots_start=$SHOTS_START"
    echo "nand=$NAND"
    echo "exit=$rc"
    date -Is
  } > "out/a5q_${tag}/meta.txt"
  rg -n "A5q|texCache|unique_xfb|FATAL|DEVICE_LOST|Validation Error|renderer backend" \
    "out/a5q_${tag}/run.log" | tail -80 || true
  return 0
}

case "$MODE" in
  switches)
    cat <<'EOF'
A5q relevant switches (defaults; unopt forces 0):
  SCR_A5F_DEFERRED_BP                 default 0
  SCR_A5G_DIRECT_INDEXED_XF           default 0
  SCR_A5H_INDEXED_XF_PLAYBACK         default 0
  SCR_A5H_DIRECT_INDEXED_XF_EXT       default 0 (reserved)
  SCR_A5I_INDEXED_XF_APPLY            default 0
  SCR_A5J_INDEXED_XF_DISPATCH         default 0
  SCR_A5K_INDEXED_XF_FLUSH_OPT        default 0
  SCR_A5L_VULKAN_DRAW_OPT             default 0
  SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT  default 0
  SCR_A5N_VULKAN_XF_UPLOAD_OPT        default 0
  SCR_A5O_VULKAN_SHADER_PIPE_OPT      default 0
  SCR_A5O_VULKAN_GEOMETRY_COPY_OPT    default 0
  SCR_A5P_VULKAN_SHADER_LOOKUP_OPT    default 0
  SCR_A5P_VULKAN_PIPELINE_CACHE_OPT   default 0
  SCR_A4N_DESC_CACHE                  default 0 (hang-prone if 1)
  SCR_A4N_PRESENT_ASYNC               default 0 (unsafe)
  SCR_A4M_PRESENT_CHAIN               default 0
  SCR_A4L_EFB_SYNC                    default 0 (1 = per-copy fence)
  SCR_A4M_XF_DEDUP                    default on unless =0
Cannot disable without code change: A4n 0x680 XF payload; A4g XF ring; A4l inline region copies.
EOF
    ;;
  unopt)
    run_vk unopt "${unopt_env[@]}"
    ;;
  vulkan)
    run_vk vulkan "${unopt_env[@]}"
    ;;
  d3d11)
    # D3D11 writes CWD shot_%04u.bmp (SCR_VK_SHOT_PREFIX is Vulkan-only).
    mkdir -p out/a5q_d3d11
    rm -f out/a5q_d3d11/*.bmp
    mark="$(mktemp)"
    touch "$mark"
    set +e
    timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 \
      SCR_SHOTS_FULL=1 \
      "${common[@]}" --renderer d3d11 | tee out/a5q_d3d11/run.log
    rc=$?
    set -e
    # Collect only full-res shots newer than this run's mark.
    python3 - <<'PY' "$mark" out/a5q_d3d11
import struct, sys, shutil
from pathlib import Path
mark, dest = Path(sys.argv[1]), Path(sys.argv[2])
mt = mark.stat().st_mtime
n = 0
for p in sorted(Path('.').glob('shot_*.bmp')):
    if p.stat().st_mtime + 0.001 < mt:
        continue
    b = p.read_bytes()
    w, h = struct.unpack_from('<ii', b, 18)
    w, h = abs(w), abs(h)
    if w != 640 or h != 480:
        continue
    shutil.copy2(p, dest / p.name)
    n += 1
print(f'collected {n} D3D 640x480 shot_*.bmp into {dest}')
if n == 0:
    sys.exit(2)
PY
    rm -f "$mark"
    {
      echo "tag=d3d11"
      echo "renderer=d3d11"
      echo "timeout=$TIMEOUT_S"
      echo "script=$SCRIPT"
      echo "shots_every=$SHOTS_EVERY shots_start=$SHOTS_START"
      echo "nand=$NAND"
      echo "exit=$rc"
      date -Is
    } > out/a5q_d3d11/meta.txt
    ;;
  compare)
    LEFT="${SCR_A5Q_LEFT:-out/a5q_d3d11}"
    RIGHT="${SCR_A5Q_RIGHT:-out/a5q_unopt}"
    python3 - <<'PY' "$LEFT" "$RIGHT"
import sys, struct, math, re
from pathlib import Path
L,R = Path(sys.argv[1]), Path(sys.argv[2])
def ordinal(p: Path):
    m = re.search(r'(\d+)\.bmp$', p.name)
    return int(m.group(1)) if m else None
def index(dirp: Path):
    out = {}
    for p in dirp.glob('*.bmp'):
        o = ordinal(p)
        if o is not None:
            out[o] = p
    return out
li, ri = index(L), index(R)
print(f'left={L} n={len(li)} right={R} n={len(ri)}')
if not li or not ri:
    print('missing captures'); sys.exit(2)
common = sorted(set(li) & set(ri))
if not common:
    print('no matching shot ordinals'); sys.exit(2)
print(f'matching ordinals={len(common)} range={common[0]}..{common[-1]}')
def load(p):
    """Return top-down RGB accessor; BMP height sign differs (D3D +h, VK -h)."""
    b=p.read_bytes(); off=struct.unpack_from('<I',b,10)[0]
    w,h=struct.unpack_from('<ii',b,18); topdown=h<0; w,h=abs(w),abs(h)
    row=((w*24+31)//32)*4
    def get(x,y):
        sy = y if topdown else (h-1-y)
        i=off+sy*row+x*3
        return b[i], b[i+1], b[i+2]
    return get,w,h
print('NOTE: same shot ordinal ≠ same game state when XFB rates diverge; treat MAE as advisory.')
# Sample evenly across the shared ordinal range (title → later gameplay).
pick = common if len(common) <= 12 else [common[i * (len(common)-1) // 11] for i in range(12)]
for o in pick:
    lf, rf = li[o], ri[o]
    lg,lw,lh=load(lf); rg,rw,rh=load(rf)
    if (lw,lh)!=(rw,rh):
        print(f'{lf.name} vs {rf.name}: size {lw}x{lh} != {rw}x{rh}'); continue
    se=0.0; ae=0.0; over=0
    bands=[('sky',0,lh//3),('geom',lh//3,2*lh//3),('hud',2*lh//3,lh)]
    band_ae={k:0.0 for k,_,__ in bands}; band_n={k:0 for k,_,__ in bands}
    step=2; samples=0
    for y in range(0,lh,step):
        for x in range(0,lw,step):
            lr,lg_,lb=lg(x,y); rr,rg_,rb=rg(x,y)
            dr,dg,db=lr-rr,lg_-rg_,lb-rb
            d2=dr*dr+dg*dg+db*db; se+=d2; ae+=math.sqrt(d2)
            if abs(dr)+abs(dg)+abs(db) > 48: over+=1
            samples+=1
            for name,y0,y1 in bands:
                if y0<=y<y1:
                    band_ae[name]+=math.sqrt(d2); band_n[name]+=1
    mae=ae/samples; rmse=math.sqrt(se/samples); pct=100.0*over/samples
    reg=' '.join(f'{k}MAE={band_ae[k]/max(1,band_n[k]):.2f}' for k,_,__ in bands)
    print(f'ord={o} {lf.name}↔{rf.name}: MAE={mae:.2f} RMSE={rmse:.2f} pct>48={pct:.2f}% {reg}')
rf_sorted=[ri[o] for o in sorted(ri)]
if len(rf_sorted)>=4:
    print('temporal RIGHT consecutive meanAbsRGB (first 8 pairs):')
    for i in range(min(8,len(rf_sorted)-1)):
        lg,lw,lh=load(rf_sorted[i]); rg,rw,rh=load(rf_sorted[i+1])
        if (lw,lh)!=(rw,rh): continue
        ae=0.0; tot=0
        for y in range(0,lh,2):
            for x in range(0,lw,2):
                lr,lg_,lb=lg(x,y); rr,rg_,rb=rg(x,y)
                ae+=abs(lr-rr)+abs(lg_-rg_)+abs(lb-rb); tot+=1
        print(f'  {rf_sorted[i].name}→{rf_sorted[i+1].name}: meanAbsRGB={ae/(3*tot):.2f}')
PY
    ;;
  *)
    echo "usage: $0 unopt|d3d11|vulkan|compare|switches" >&2
    exit 2
    ;;
esac
