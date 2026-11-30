#!/usr/bin/env bash
# A5q: Vulkan visual correctness regression harness (not a performance bench).
# Usage:
#   tools/a5q_vulkan_visual_regression.sh unopt|d3d11|vulkan|compare|switches|matrix
#
# unopt  — Vulkan with all A5F–A5P opts off (correctness baseline)
# d3d11  — D3D11 reference capture (same input script / shot window)
# vulkan — Vulkan with caller-supplied SCR_* (defaults: all A5 opts off)
# compare — scene-marker align (stage + xfb_since_stage) then regional MAE
# matrix  — print feature-isolation checklist (run individually with env)
# switches — print relevant switch defaults and effective env
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
MODE="${1:-}"
NAND="${SCR_NAND:-out/test_nand}"
TIMEOUT_S="${SCR_A5Q_TIMEOUT:-180}"
SCRIPT="${SCR_A5Q_INPUT:-tools/a5q_tr1_enter.txt}"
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
  # Pace input by XFB so Vulkan menu slowdown cannot burn world-map navigation early.
  SCR_A5Q_SCRIPT_BY_XFB=1
  # SCR_A1B_POSE_CAPTURE hangs the Vulkan GX thread (~10s); leave off unless diagnosing.
  SCR_A1B_POSE_CAPTURE=0
)

run_vk() {
  local tag="$1"; shift
  mkdir -p "out/a5q_${tag}"
  rm -f "out/a5q_${tag}/"*.bmp "out/a5q_${tag}/"*.json out/a5q_vk_shot_*.bmp out/a5q_vk_shot_*.bmp.json
  set +e
  timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 \
    SCR_VK_SHOT_PREFIX=out/a5q_vk_shot "$@" \
    "${common[@]}" --renderer vulkan | tee "out/a5q_${tag}/run.log"
  local rc=$?
  set -e
  cp -f out/a5q_vk_shot_*.bmp "out/a5q_${tag}/" 2>/dev/null || true
  cp -f out/a5q_vk_shot_*.bmp.json "out/a5q_${tag}/" 2>/dev/null || true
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
    # D3D11 writes CWD shot_%04u.bmp (+ .json sidecars from A5q).
    mkdir -p out/a5q_d3d11
    rm -f out/a5q_d3d11/*.bmp out/a5q_d3d11/*.json
    mark="$(mktemp)"
    touch "$mark"
    set +e
    timeout "$TIMEOUT_S" tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 \
      SCR_SHOTS_FULL=1 SCR_A5Q_SCRIPT_BY_XFB=1 SCR_A1B_POSE_CAPTURE=0 \
      "${common[@]}" --renderer d3d11 | tee out/a5q_d3d11/run.log
    rc=$?
    set -e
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
    meta = Path(str(p) + '.json')
    if meta.exists():
        shutil.copy2(meta, dest / meta.name)
    n += 1
print(f'collected {n} D3D 640x480 shot_*.bmp (+json) into {dest}')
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
import sys, struct, math, json, re
from pathlib import Path
L,R = Path(sys.argv[1]), Path(sys.argv[2])

def load_meta(bmp: Path):
    j = Path(str(bmp) + '.json')
    if not j.exists():
        return None
    try:
        return json.loads(j.read_text())
    except Exception:
        return None

def load_bmp(p):
    b=p.read_bytes(); off=struct.unpack_from('<I',b,10)[0]
    w,h=struct.unpack_from('<ii',b,18); topdown=h<0; w,h=abs(w),abs(h)
    row=((w*24+31)//32)*4
    def get(x,y):
        sy = y if topdown else (h-1-y)
        i=off+sy*row+x*3
        return b[i], b[i+1], b[i+2]
    return get,w,h

def catalog(dirp: Path):
    rows=[]
    for p in sorted(dirp.glob('*.bmp')):
        m=load_meta(p)
        rows.append((p,m))
    return rows

def mae_pair(lf, rf):
    lg,lw,lh=load_bmp(lf); rg,rw,rh=load_bmp(rf)
    if (lw,lh)!=(rw,rh):
        return None
    bands=[('sky',0,lh//3),('geom',lh//3,2*lh//3),('hud',2*lh//3,lh)]
    # also HUD corner (top-left) and character centre for TR1
    regions=bands+[('hudTL',0,90),('charC',0,0)]
    band_ae={k:0.0 for k,_,_, in [(a,b,c) for a,b,c in bands]}; band_n={k:0 for k in band_ae}
    se=ae=0.0; over=0; samples=0
    hud_ae=0.0; hud_n=0; char_ae=0.0; char_n=0
    step=2
    for y in range(0,lh,step):
        for x in range(0,lw,step):
            lr,lg_,lb=lg(x,y); rr,rg_,rb=rg(x,y)
            dr,dg,db=lr-rr,lg_-rg_,lb-rb
            d=math.sqrt(dr*dr+dg*dg+db*db)
            se+=dr*dr+dg*dg+db*db; ae+=d
            if abs(dr)+abs(dg)+abs(db)>48: over+=1
            samples+=1
            for name,y0,y1 in bands:
                if y0<=y<y1:
                    band_ae[name]+=d; band_n[name]+=1
            if x<220 and y<90:
                hud_ae+=d; hud_n+=1
            if 220<=x<420 and 200<=y<400:
                char_ae+=d; char_n+=1
    return {
        'mae': ae/samples, 'rmse': math.sqrt(se/samples), 'pct': 100*over/samples,
        'bands': {k: band_ae[k]/max(1,band_n[k]) for k in band_ae},
        'hudTL': hud_ae/max(1,hud_n), 'charC': char_ae/max(1,char_n),
    }

lc, rc = catalog(L), catalog(R)
print(f'left={L} bmp={len(lc)} meta={sum(1 for _,m in lc if m)} right={R} bmp={len(rc)} meta={sum(1 for _,m in rc if m)}')
if not lc or not rc:
    print('missing captures'); sys.exit(2)

# Prefer stage + xfb_since_stage (+ optional playerPos) alignment when sidecars exist.
l_marked=[(p,m) for p,m in lc if m and m.get('stage')]
r_marked=[(p,m) for p,m in rc if m and m.get('stage')]
pairs=[]
unmatched=[]
def pos_d(a,b):
    pa,pb=a.get('playerPos'),b.get('playerPos')
    if not (a.get('playerOk') and b.get('playerOk') and pa and pb and len(pa)==3 and len(pb)==3):
        return 0.0
    return sum(abs(float(pa[i])-float(pb[i])) for i in range(3))

if l_marked and r_marked:
    used=set()
    for rp,rm in r_marked:
        stage=rm.get('stage','')
        since=int(rm.get('xfb_since_stage') or 0)
        best=None; best_score=10**18
        for i,(lp,lm) in enumerate(l_marked):
            if i in used: continue
            if lm.get('stage')!=stage: continue
            d_since=abs(int(lm.get('xfb_since_stage') or 0)-since)
            # Secondary: player position distance when both poses valid.
            score=d_since*1000.0 + pos_d(lm,rm)
            if score<best_score:
                best_score=score; best=(i,lp,lm,d_since)
        if best is None:
            unmatched.append((rp.name, stage, since)); continue
        i,lp,lm,d=best
        used.add(i)
        pairs.append((lp,lm,rp,rm,d))
    print(f'marker pairs={len(pairs)} unmatched_right={len(unmatched)} (stage + since + pose)')
    for u in unmatched[:8]:
        print(f'  unmatched: {u[0]} stage={u[1]} since={u[2]}')
else:
    print('WARNING: missing stage sidecars — falling back to ordinal match (advisory only; NOT acceptance)')
    def ordn(p):
        m=re.search(r'(\d+)\.bmp$', p.name); return int(m.group(1)) if m else None
    li={ordn(p):p for p,_ in lc if ordn(p) is not None}
    ri={ordn(p):p for p,_ in rc if ordn(p) is not None}
    for o in sorted(set(li)&set(ri)):
        pairs.append((li[o],None,ri[o],None,None))

if not pairs:
    print('no comparable pairs'); sys.exit(2)

# Prefer stg110 / outdoor-ish pairs when available; else sample.
stg=[p for p in pairs if (p[1] or p[3]) and ((p[1] or {}).get('stage')=='stg110' or (p[3] or {}).get('stage')=='stg110')]
pick = stg if stg else pairs
if len(pick)>12:
    pick=[pick[i*(len(pick)-1)//11] for i in range(12)]

for lp,lm,rp,rm,d in pick:
    r=mae_pair(lp,rp)
    if not r:
        print(f'{lp.name} vs {rp.name}: size mismatch'); continue
    st=(rm or lm or {}).get('stage','?')
    since_l=(lm or {}).get('xfb_since_stage','-')
    since_r=(rm or {}).get('xfb_since_stage','-')
    reg=' '.join(f'{k}={v:.2f}' for k,v in r['bands'].items())
    print(f'stage={st} sinceL={since_l} sinceR={since_r} dSince={d} {lp.name}↔{rp.name}: '
          f'MAE={r["mae"]:.2f} RMSE={r["rmse"]:.2f} pct>48={r["pct"]:.2f}% {reg} '
          f'hudTL={r["hudTL"]:.2f} charC={r["charC"]:.2f}')

# Temporal flicker on RIGHT within same stage
print('temporal RIGHT (same stage, consecutive by xfb_since_stage):')
by_stage={}
for p,m in rc:
    if not m: continue
    by_stage.setdefault(m.get('stage',''), []).append((int(m.get('xfb_since_stage') or 0), p))
for st, items in by_stage.items():
    items=sorted(items)
    if len(items)<2: continue
    shown=0
    for i in range(len(items)-1):
        if shown>=4: break
        a,b=items[i][1],items[i+1][1]
        lg,lw,lh=load_bmp(a); rg,rw,rh=load_bmp(b)
        if (lw,lh)!=(rw,rh): continue
        ae=0.0; tot=0
        for y in range(0,lh,2):
            for x in range(0,lw,2):
                lr,lg_,lb=lg(x,y); rr,rg_,rb=rg(x,y)
                ae+=abs(lr-rr)+abs(lg_-rg_)+abs(lb-rb); tot+=1
        print(f'  [{st}] {a.name}→{b.name}: meanAbsRGB={ae/(3*tot):.2f}')
        shown+=1
PY
    ;;
  matrix)
    cat <<'EOF'
A5q feature isolation (enable ONE env at a time on top of unopt):
  1) baseline unopt (all 0)
  2) SCR_A4L_EFB_SYNC=1
  3) SCR_A5F_DEFERRED_BP=1
  4) SCR_A5G_DIRECT_INDEXED_XF=1
  5) SCR_A5H_INDEXED_XF_PLAYBACK=1
  6) SCR_A5I_INDEXED_XF_APPLY=1
  7) SCR_A5J_INDEXED_XF_DISPATCH=1
  8) SCR_A5K_INDEXED_XF_FLUSH_OPT=1
  9) SCR_A5L_VULKAN_DRAW_OPT=1
 10) SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT=1
 11) SCR_A5N_VULKAN_XF_UPLOAD_OPT=1
 12) SCR_A5O_VULKAN_SHADER_PIPE_OPT=1
 13) SCR_A5O_VULKAN_GEOMETRY_COPY_OPT=1
 14) SCR_A5P_VULKAN_SHADER_LOOKUP_OPT=1
 15) SCR_A5P_VULKAN_PIPELINE_CACHE_OPT=1
Run one cell: SCR_A5Q_TIMEOUT=150 SCR_A5L_VULKAN_DRAW_OPT=1 tools/a5q_vulkan_visual_regression.sh vulkan
Then: SCR_A5Q_RIGHT=out/a5q_vulkan tools/a5q_vulkan_visual_regression.sh compare
Or: tools/a5q_vulkan_visual_regression.sh matrix-run   # executes each cell sequentially
EOF
    ;;
  matrix-run)
    mkdir -p out/a5q_matrix
    cells=(
      "baseline:"
      "a4l_efb_sync:SCR_A4L_EFB_SYNC=1"
      "a5f:SCR_A5F_DEFERRED_BP=1"
      "a5g:SCR_A5G_DIRECT_INDEXED_XF=1"
      "a5h:SCR_A5H_INDEXED_XF_PLAYBACK=1"
      "a5i:SCR_A5I_INDEXED_XF_APPLY=1"
      "a5j:SCR_A5J_INDEXED_XF_DISPATCH=1"
      "a5k:SCR_A5K_INDEXED_XF_FLUSH_OPT=1"
      "a5l:SCR_A5L_VULKAN_DRAW_OPT=1"
      "a5m:SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT=1"
      "a5n:SCR_A5N_VULKAN_XF_UPLOAD_OPT=1"
      "a5o_pipe:SCR_A5O_VULKAN_SHADER_PIPE_OPT=1"
      "a5o_geom:SCR_A5O_VULKAN_GEOMETRY_COPY_OPT=1"
      "a5p_look:SCR_A5P_VULKAN_SHADER_LOOKUP_OPT=1"
      "a5p_cache:SCR_A5P_VULKAN_PIPELINE_CACHE_OPT=1"
    )
    summary=out/a5q_matrix/summary.txt
    : > "$summary"
    for cell in "${cells[@]}"; do
      name="${cell%%:*}"
      extra="${cell#*:}"
      echo "=== matrix cell $name ($extra) ===" | tee -a "$summary"
      # shellcheck disable=SC2086
      if [[ -n "$extra" ]]; then
        env $extra bash "$0" vulkan
      else
        bash "$0" unopt
      fi
      dest="out/a5q_matrix/$name"
      rm -rf "$dest"
      if [[ "$name" == baseline ]]; then
        cp -a out/a5q_unopt "$dest"
      else
        cp -a out/a5q_vulkan "$dest"
      fi
      stage=$(rg -o "stage context 'stg[0-9]+'" "$dest/run.log" | tail -1 || true)
      xfb=$(rg -o "unique_xfb [0-9.]+" "$dest/run.log" | tail -3 | tr '\n' ' ' || true)
      echo "cell=$name stage=$stage $xfb" | tee -a "$summary"
    done
    echo "matrix-run complete → $summary"
    ;;
  *)
    echo "usage: $0 unopt|d3d11|vulkan|compare|matrix|matrix-run|switches" >&2
    exit 2
    ;;
esac
