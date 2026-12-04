# A102 — Sonic Colors Recomp vs Black Knight Recomp: Performance Comparison

**Status:** read-only investigation (no ports, no flag changes, no branch switches).  
**Hardware context:** Ryzen 5 7600X + RTX 3080 (Linux).  
**Primary:** `/home/volt/Decomp/SonicColorsRecomp`  
**Reference:** `/home/volt/Decomp/SonicColorsRecomp/external/BlackKnightRecomp`

Supporting artefacts: `out/blackknight_comparison/`. Large dumps stay there, not in this document.

---

## 1. Repository inspection

| | Sonic Colors Recomp (SCR) | Black Knight Recomp (BKR) |
|---|---|---|
| Path | workspace root | `external/BlackKnightRecomp` |
| Remote | origin (this repo) | `https://github.com/yunophilia/BlackKnightRecomp.git` |
| Branch | `main` | `main` (= `origin/main`) |
| HEAD | `82047a6` — *Enable A5a–A5e typed GX adapters by default (A101)* | `497c652` — *Release: private inputs per region… (#22)* (2026-11-16) |
| Latest remote | matches `origin/main` at investigation time | matches `origin/main` |
| Working tree | **dirty** uncommitted A102 WIP (`gx_defer*`, `renderer.cpp` MaterialSnapshot gen reuse, `CMakeLists.txt`) — **not** treated as A101 evidence | clean vs `origin/main` |
| Generated / binary | present (`generated/`, built apps) | **no** `generated/`, **no** `out/` binary, **no** REN* game data on this machine |
| Runtime profiling | yes — `out/a101_repro/` (TR1 outdoor / RTX) | **not possible here** (see §4) |

### Build configuration (intent-comparable)

Both default to **`RelWithDebInfo`** when `CMAKE_BUILD_TYPE` is unset.

| Setting | SCR | BKR |
|---|---|---|
| Default config | RelWithDebInfo | RelWithDebInfo |
| `ppcrecomp` (GCC/Clang) | `-O2 -fno-exceptions -fno-strict-aliasing -w` | same |
| `ppcrecomp` (MSVC) | `/O2 /Ob1 /GS- /EHs-c- /Z7` (Ob1 to avoid OOM) | `/O2 /Ob2 /GS- /EHs-c-` |
| App target RelWithDebInfo | `/Ob2` (MSVC) | `/Ob2` (MSVC) |
| LTO | not enabled as a project-wide IPO policy in either CMake root sampled | same |
| Graphics API | **Vulkan only (A7v)** | **D3D11** (+ dxvk-native on Linux) |
| Assertions / A5* prof | opt-in env (`SCR_A5A_PROF`, etc.); A101 defaults leave A5a–A5e **on** | no A5* typed path |

Compiler intent is comparable for recompiled PPC (`-O2`). Backend and GX stack differ radically; that dominates any micro-flag parity.

### Recompiler / runtime architecture (high level)

SCR is explicitly a **BlackKnightRecomp fork** adapted for SNCP8P (`docs/ARCHITECTURE.md`): same PPC→C++ tools + Wii HLE runtime shape, then a large native-GX / Vulkan migration (A5–A101).

| Layer | SCR | BKR |
|---|---|---|
| Guest functions | ~38.5k (SNCP8P) → ~313 TUs | ~28.8k USA / ~30.4k multi-region shared |
| Tools | `tools/recomp.py` (~1176 LOC) | `tools/recomp.py` (~1153 LOC); files differ |
| GX FIFO | dual-core 32 MiB ring → `GpuThread` → `RunCommands` | same model (`docs/progress.md` Threading notes) |
| Live GX state | `g_gx` + **NativeBP / NativeTransform / snapshots / sealed packets** | live `g_gx` only |
| Draw path | `Flush` → `CaptureMaterialSnapshot` → `GfxDrawBatch` → `NativeRender_SubmitDraw` → Vulkan | `Flush` → `BuildVSKey`/`BuildPSKey` → D3D11 bind → `DrawIndexed` |
| Backend size | `vulkan_backend.cpp` ~5269 LOC | `renderer.cpp` D3D11 path ~2103 LOC total file |

---

## 2. Subsystem comparison

### A. PowerPC recompilation

| Topic | Assessment |
|---|---|
| Strategy | Both: static PPC→C++ via shared DolRecomp-style tooling; function objects + dispatch table |
| Code quality | Same family; SCR `recomp.py` is a small delta (~23 LOC) over BKR — **not** the primary perf gap |
| Guest size | SCR ~34% more functions (Colors vs Black Knight) → more I-cache / binary size pressure, not per-instruction helper cost |
| Helpers | Both use shared runtime helpers for loads/stores, FP, branches; no evidence BKR emits systematically “better” native code |
| Interpreter | Neither relies on a hot interpreter fallback for normal gameplay paths |

**Verdict:** Recompilation quality is **similar**. Apparent BKR “speed” is not explained by superior host codegen.

### B. GX / graphics command processing (critical for SCR)

| Concern | SCR | BKR |
|---|---|---|
| FIFO ingress | write-gather → ring → `ProcessFifo` / `RunCommands` (`runtime/gx/gx_fifo.cpp`, ~969 LOC) | same shape (~612 LOC); fewer liveness/wakeup paths |
| Typed SDK adapters | **A5a–A5e default-on** (`gfx_direct.cpp` ~1818 LOC): Imm XF, BP, texobj, etc. bypass FIFO encode | **none** — SDK → FIFO bytes → decode |
| BP handling | NativeBP ownership (A97), transactional A98, A5b nop-skip, A5f opt-in defer | `LoadBP` → often `Flush`; live BP regs |
| XF | NativeTransform / sealed XF (A94); Imm + indexed paths | `LoadXF` → dirty flag → **full `UpdateSubresource(s_xfBuf, g_gx.xfmem)`** on Flush |
| Display lists | nested decode + A99 drain/wakeup hardening | DL support (soak-found bugs historically fixed) |
| Draw preparation | MaterialSnapshot + pipeline/vertex snapshots + packet seal | BuildVS/PSKey from live regs each Flush |
| State → GPU | immutable `NativeDrawPacket` | immediate D3D11 state machine |

**Design principle in BKR:** keep a live GX register file and, on each Flush, rebuild shader keys and issue a D3D11 draw. Minimal abstraction between FIFO and API.

**Design principle in SCR:** preserve GX guest semantics while moving ownership to native sealed state (A84–A99 constraints), then execute on Vulkan. Extra transport exists to make that boundary correct — A101 removes some FIFO round-trips; Flush/snapshot work remains.

BKR does **not** avoid FIFO decode via typed adapters; if it feels faster, it is despite a *simpler, more FIFO-heavy* command path, under a **lighter game GX load**.

### C. Graphics submission (D3D11 vs Vulkan)

| Concern | SCR | BKR |
|---|---|---|
| Native draw | sealed packet + Vulkan cmdbuf | live constants + `DrawIndexed` |
| Geometry | packed `NativeVertex` (A7i) + HostVertex fallback; A5m/A5o rings (32 MiB) | `HostVertex` + **NO_OVERWRITE** VB/IB rings (documented fix for WRITE_DISCARD stalls) |
| Shaders | native IR → GLSL, pipeline cache | HLSL VS/PS keyed by `VSKey`/`PSKey` |
| XF upload | versioned XF SSBO ring (A4g) | full xfmem `UpdateSubresource` when dirty |
| Sync | fence-aware retirement, Sync submit | D3D11 immediate context; `GX_SyncGPU` on CP/EFB peeks |
| Present | Vulkan present + VI/XFB (A100 SelectThread softlock work) | D3D11 + VI; holds ≥58.3 fps samples at 3× in TAS suite |

SCR already absorbed BKR’s ring-buffer lesson (A5m). Remaining cost is **per-draw seal + Vulkan recording**, not “missing rings”.

### D. Runtime / OS / synchronisation

| Concern | SCR | BKR |
|---|---|---|
| Scheduling | OS fibers + dual-core GX (inherited) | same foundation |
| FIFO liveness | A98/A99 transactional BP + GpuThread drain/Wake/ReserveSlot | simpler ring + `s_gpuLock` |
| VI / XFB | A100 guest VI softlock mitigations; intermittent outdoor stalls still reported | TAS 60 Hz logic / render split documented; no SCR-class softlock saga |
| Audio | AX HLE (shared lineage) | same family |
| Sync points | CP status, FIFO ptr, EFB peeks → `GX_SyncGPU` | same pattern |

SCR pays **extra correctness synchronisation** for Colors-specific hangs. That is not “unnecessary” vs BKR without proving equivalent guest behaviour.

### E. Memory / allocation

| Concern | SCR | BKR |
|---|---|---|
| Guest RAM | shared PhysPtr model | shared |
| Per-draw copies | snapshot capture; geom ring copies (A5o word-oriented) | vert/index into rings; full XF blob when dirty |
| Hashing | EFB-copy RAM fingerprints at Flush; Hash64 multi-lane (shared idea) | texture validate **once per frame**; Hash64 4 lanes |
| Temporaries | MaterialSnapshot / keys / packet fields each Flush (A102 WIP: gen-gated reuse) | VSKey/PSKey stack rebuild |

---

## 3. Benchmark methodology and what was measured

### Fairness rules applied

- No FPS-as-proof that one *codebase* is faster.
- Separate: game content, guest IPC, graphics volume, compiler config, runtime architecture, implementation efficiency.
- Do not invent BKR counters that do not exist locally.

### Sonic Colors (measured)

- Workload: Tropical Resort 1 outdoor / A101 harness (`tools/a101_tr1_bench.sh`, `out/a101_repro/`).
- Config: RelWithDebInfo-class binary; A5a–A5e default-on **after**; matched baseline with A5a–A5e forced off.
- Hardware: RTX 3080 path (scale=1 TR1 windows; outdoor scale varies in logs).
- **Fresh code note:** HEAD `82047a6` + dirty A102 WIP. A101 tables below are from `out/a101_repro/` (committed A101 behaviour). Dirty tree was **not** used as the comparison baseline.

Matched ~80 Mi FIFO window (`out/blackknight_comparison/scr_a101_extract/a101_matched_80m.json`):

| Arm | fifoIn | topDecodeMs | xfImm | bpMs | drawMs | avoided | draws |
|---|---:|---:|---:|---:|---:|---:|---:|
| baseline (A5a–e off) | 77.6 M | 11373 | 698 | 8858 | 959 | 0.31 M | 2.45 M |
| after (A101 defaults) | 78.9 M | 9319 | 307 | 7913 | 442 | 6.63 M | 1.09 M |

Interpretation: **FIFO/BP decode still dominates CPU** post-A101 (~7.9 s BP category over the window). Draw/Flush category is smaller but still material. Outdoor early segments can hold ~60 unique_xfb with rising `draws/xfb` as the stage loads (`out/a101_repro/outdoor/r1/`).

### Black Knight (not measured on this machine)

Blockers (see `out/blackknight_comparison/limits/README.md`):

1. No `generated/` recompiled sources in the checkout.
2. No built `BlackKnightRecomp` binary.
3. No game disc/data under local Games / AppImage paths searched.

**Claimed** (upstream docs, not re-run here): Misty Lake / mission scripts hold ≥58.3 fps at 3× internal; remaining CPU mostly **vertex loader (~20%) + GX FIFO parser** (`docs/progress.md`).

### Unavailable BKR counters

Per-draw ms, FIFO category ms, Vulkan timestamps, SCR-style `A5e-present` lines — **not collected**. Do not treat README fps as a matched CPU-ms comparison.

---

## 4. Largest performance differences (ranked)

Impact estimates for SCR are from A101 timings + static path cost. BKR side is architectural / documented, not co-profiled.

| # | Subsystem | SCR | BKR | Difference | Measured evidence | Potential benefit | Compatibility risk | Portability | Recommendation |
|---|---|---|---|---|---|---|---|---|---|
| 1 | Guest GX volume / engine | Hedgehog outdoor: multi‑Mi FIFO, draws/xfb 10→100s+ | Stage‑1 Misty Lake; lighter FIFO | Different games | SCR outdoor logs; BKR TAS 60@3× claim | N/A (content) | N/A | Reject as “fix SCR by copying BKR” | **Reject** as root “code is slow” proof |
| 2 | FIFO BP decode CPU | `RunCommands` BP-heavy; A5b/c/d/e reduce but bpMs still ~7.9 s / ~79 Mi | FIFO→`LoadBP` only; no typed bypass | SCR still pays huge BP traffic; BKR pays decode but less volume | A101 `bpMs` / `topDecodeMs` | Further typed / coalesce BP (A5f+) | A97/A98 NativeBP, A84 order | Adapt | **Investigate / adapt** |
| 3 | Flush → snapshot → packet | `Flush` → `CaptureMaterialSnapshot` → seals → `NativeRender_SubmitDraw` | `Flush` → BuildVS/PSKey → D3D11 DrawIndexed | Extra native boundary work per draw | SCR `drawMs`; code paths | Gen-gated snapshot reuse (A102 WIP direction) | Must keep A90/A94/A97 gens correct | Adapt | **Adapt** |
| 4 | Graphics API model | Vulkan cmdbuf, descriptors, fences (~5k LOC) | Immediate D3D11 context | More CPU bookkeeping / different stall profile | Static size; BKR WRITE_DISCARD lesson | Already have rings; trim per-draw Vulkan setup | A7v must stay Vulkan | Adapt carefully | **Investigate** |
| 5 | XF upload strategy | Sealed XF / SSBO ring | Full `xfmem` UpdateSubresource when dirty | BKR may over-copy XF; SCR pays seal/compare | BKR `renderer.cpp` Flush; SCR A4g/A94 | Prefer dirty-range / gen skip (SCR already ahead in places) | A94 ownership | SCR keep; don’t copy BKR full-blob | **Reject** BKR full XF blob |
| 6 | Typed GX adapters | A5a–A5e default-on | Absent | SCR **already more advanced** on transport removal | A101 −18% topDecode @ ~79 Mi | Extend coverage (more SDK entrypoints) | FIFO vs typed order (A84) | SCR-native | **Adopt** (continue SCR path) |
| 7 | Vertex loader | HostVertex + DecodePacked | HostVertex only | Dual path complexity; packed helps Vulkan | BKR docs ~20% CPU in loader | Ensure packed path is exclusive on hot draws | Vertex semantics | Adapt | **Investigate** |
| 8 | Texture / EFB validation | Per-Flush EFB RAM fingerprint possible | Once-per-frame texture validate | SCR may over-hash | SCR Flush EFB lookup; BKR progress note | Frame-coalesce fingerprints | Stale EFB-copy bugs (sky) | Adapt | **Investigate** |
| 9 | FIFO / VI liveness | A98–A100 complexity in `gx_fifo` / VI | Simpler SyncGPU model | Correctness tax; softlocks still intermittent | A100 docs; outdoor stalls | Keep correctness; profile wakeups only | Guest VI/XFB | Not a BKR copy | **Reject** simplifying away A100 |
| 10 | Recompiler / `-O2` | Same family | Same family | Not the gap | LOC delta tiny | Low | Low | — | **Reject** as primary lever |

---

## 5. Unnecessary GX compatibility costs? (post-A101)

Remaining SCR work after A101 (still present by design):

| Stage | Still paying? | vs BKR | Removable without breaking A84/A93–A99? |
|---|---|---|---|
| FIFO / DL ingress | Yes for non-adapted SDK paths | BKR always | Only by more typed adapters / guest patches |
| Direct SDK adapters | Paying typed path (cheaper than FIFO) | BKR has none | Keep; expand |
| Typed command processing | Yes | N/A | Keep ordered vs FIFO |
| BP native updates | Yes (correct) | Live BP | Don’t drop NativeBP |
| XF reg/mem + indexed XF | Yes | Live XF + full upload | Don’t drop A94; refine dirty tracking |
| Material / pipeline / vertex snapshots | Yes every Flush (reuse WIP unclean) | Keys rebuilt from live regs | **Gen-gated reuse** is the SCR-shaped win |
| Draw packet creation | Yes | No packets | Keep seals; shrink capture |

**Principle:** remove **redundant transport** (encode→decode, duplicate key rebuilds, empty Flush), not guest-visible GX semantics. BKR’s “directness” is D3D11 immediacy, not a portable GX ownership model for SCR’s Vulkan seals.

---

## 6. Opportunity categories

### Category 1 — Directly portable

- Continue **typed SDK → GX-thread** expansion (SCR already past BKR here).
- Texture / CI validation **once per frame** where SCR still re-validates more often (BKR documented win) — only where EFB-copy freshness allows.
- Keep / extend **VB/IB rings** (both projects); avoid any regression to discard-map stalls.

### Category 2 — Adaptable (redesign around SCR native owners)

- **Generation-gated MaterialSnapshot / pipeline snap reuse** (A97 `NativeBP::Generation` + A94 `RegGeneration`) — unfinished A102 WIP direction; do not land from dirty tree without A102 process.
- Deeper **A5f-style** empty Flush / OnBP coalesce with NativeBP Commit rules.
- Reduce **per-draw Vulkan** descriptor/pipeline churn while keeping packet immutability.
- Frame-coalesced EFB fingerprinting without resurrecting stale EFB-copy textures.
- Ensure **DecodePacked** is the only hot vertex path for outdoor draws.

### Category 3 — Not suitable

- Reverting to **live BuildVSKey → D3D11 DrawIndexed** Flush (abandons A7v / native seals).
- Copying **full xfmem UpdateSubresource** as the XF strategy.
- Dropping **A98/A99/A100** liveness for “simpler like BKR”.
- Using **BKR fps** or stage-1 workload as proof SCR architecture is slower.
- Porting BKR graphics code assuming GX semantics equivalence without A84/A93 execution-time CP / NativeBP tests.

---

## 7. CPU vs GPU bottleneck (SCR evidence)

On TR1 RTX A101 outdoor / matched windows:

- **CPU FIFO/BP decode** is the largest *instrumented* host cost (`topDecodeMs`, `bpMs`).
- **Draw/Flush** category is secondary but grows with outdoor draw counts.
- Early outdoor can still show ~60 unique_xfb with modest `draws/xfb`; late outdoor / softlock-sensitive runs are not stable fps proofs.
- Present wait appears in status lines (~4–5 ms present samples early outdoor) — not the A101 hotspot that motivated typed adapters.
- BKR docs historically blamed **CPU** (VB map stalls, then vertex loader + FIFO), not GPU fill, at 3× on their content.

Without co-profiled BKR on the same GPU, do **not** claim SCR is GPU-bound relative to BKR.

---

## 8. Suggested implementation roadmap (investigation only — do not implement in A102 comparison)

1. **Finish A102 process properly:** decide A5f default-on with matched TR1 evidence; land or reject MaterialSnapshot gen reuse with tests — on a clean tree after this report.
2. **A103 candidate:** next highest BP/FIFO category after A5f (more direct BP/TEV entrypoints or DL-heavy paths) with A101-style MEASURE.
3. **Parallel track:** profile Flush/snapshot/Vulkan submit with existing counters (narrow `drawMs`) — gen-gated snaps if A5f is flat.
4. **Do not** open a “port BKR renderer” milestone.

---

## 9. Final report answers

### 1. Most important architectural differences

- Shared static recomp + dual-core FIFO foundation.
- SCR: **native sealed GX → Vulkan**; BKR: **live GX → D3D11**.
- SCR: typed FIFO bypass (A5); BKR: none.
- SCR: larger guest + heavier outdoor GX; BKR: smaller game, proven 60 Hz stage scripts.

### 2. Measured reasons BKR “performs better”?

**Not demonstrated on this hardware.** BKR could not be built or profiled locally. Upstream holds 60 fps on lighter content with a simpler immediate GPU path. SCR’s measured hotspot remains **FIFO/BP CPU** even after A101, plus native Flush/seal cost BKR does not pay. Apparent gap is likely **(game GX load) + (native/Vulkan boundary overhead)**, not better PPC codegen.

### 3–6. Five highest-value SCR improvements

| Rank | Improvement | Files / functions | Safe to adopt? |
|---|---|---|---|
| 1 | Expand / deepen typed BP & related adapters beyond A101 | `runtime/gx/gfx_direct.cpp`, `gx_fifo.cpp` `RunCommands` | Yes with A84 order tests |
| 2 | Gen-gated MaterialSnapshot / pipeline reuse | `renderer.cpp` `CaptureMaterialSnapshot`, `Flush`; `NativeBP::Generation`, `NativeTransform::RegGeneration` | Needs A102 verification (dirty WIP today) |
| 3 | A5f empty Flush / OnBP defer default-on if MEASURE wins | `gx_defer.cpp`, `Render_Flush` / `Render_OnBP` | Investigate; NativeBP Commit must stay immediate |
| 4 | Trim per-draw Vulkan bind/record while keeping packets | `native_render.cpp`, `vulkan_backend.cpp` submit path | Investigate; keep A7 seals |
| 5 | Frame-scope texture/EFB validate coalesce | Flush texture / `VkGx_QueryEfbCopyMeta` fingerprint path | Investigate; sky EFB bugs |

### 7. Should not be copied

- D3D11 immediate Flush model wholesale.
- Full XF blob upload.
- Ignoring SCR VI/FIFO liveness fixes.
- FPS comparisons as architecture proof.

### 8. Next implementation milestone

**A102 (optimisation land):** matched post-A101 TR1 baseline → A5f default-on decision **or** gen-gated snapshot reuse — whichever MEASURE picks — with `scr_a102_*` tests, outdoor evidence, docs. **This comparison document is not that land.**

---

## Appendix — artefact index

| Path | Contents |
|---|---|
| `out/blackknight_comparison/architecture/repo_status.txt` | Branch/HEAD/remotes |
| `out/blackknight_comparison/architecture/file_sizes.json` | Key file LOC |
| `out/blackknight_comparison/scr_a101_extract/a101_matched_80m.json` | Matched A101 counters |
| `out/blackknight_comparison/limits/README.md` | BKR profile blockers |
| `out/a101_repro/` | Full SCR A101 logs / MEASURE (historical + primary SCR evidence) |
