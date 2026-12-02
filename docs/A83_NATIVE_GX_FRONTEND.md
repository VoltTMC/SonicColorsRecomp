# A83 — Native GX Front-End: Indexed XF Vertical Slice

## Status

**Shipped on `main`.** Indexed XF operation family (A5g–A5k) is **default-on**. A5q outdoor sign-off remains **CLOSED** (A82). A5l–A5p remain default-on. A81 sticky invalidation preserved.

## Audit summary (remaining GX compatibility)

| Layer | Role after A83 |
|-------|----------------|
| Recompiled GX SDK | Guest entry; most hot SDK calls still FIFO or opt-in direct (A5a–A5f) |
| **Indexed XF (0x20/0x28)** | **Direct typed path default** → shared `GX_ApplyIndexedXf` |
| FIFO / display lists | Required for DL recording and non-adapted SDK; Tex/Light idx (`0x30`/`0x38`) share typed cmd (A85) |
| BP / CP / TEV / Imm XF | Still compatibility + selective A5a–A5f adapters (mostly opt-in) |
| `g_gx` / `GfxDrawBatch` | Canonical mutable GX state until sealed into native packets |
| NativeRender → Vulkan | Unchanged (A7*); backend does not consume BP/CP/XF register protocol |

Highest-value remaining hot-path protocol (pre-A83 evidence): **indexed XF** — ~4–6× of Imm XF wall, tens of MiB FIFO encode/decode avoided when direct adapters are enabled (see A5g–A5k benches).

## Migrated operation family

**Indexed position/normal matrix loads** via:

- `GXLoadPosMtxIndx` @ `8036EE60` → CP array 12, 12 floats, FIFO op `0x20`
- `GXLoadNrmMtxIndx3x3` @ `8036EEF0` → CP array 13, 9 floats, FIFO op `0x28`

Companion default-on opts on the shared apply/playback path:

| Switch | Default | Role |
|--------|---------|------|
| `SCR_A5G_DIRECT_INDEXED_XF` | **ON** (`0` disables) | SDK → `EnqueueXfIdx` / typed ring |
| `SCR_A5H_INDEXED_XF_PLAYBACK` | **ON** | Empty Flush skip; consecutive idx decode |
| `SCR_A5I_INDEXED_XF_APPLY` | **ON** | Bulk BE convert; identical-payload dirty skip |
| `SCR_A5J_INDEXED_XF_DISPATCH` | **ON** | Consecutive FIFO/DL idx + batched notes |
| `SCR_A5K_INDEXED_XF_FLUSH_OPT` | **ON** | Flush tex-decode skip on Vulkan cache hit |
| `SCR_A5H_DIRECT_INDEXED_XF_EXT` | **ON** (A85) | Tex/Light typed idx banks; no SNCP8P SDK writers (DL FIFO) |

Profiling (`SCR_A5A_PROF` / `SCR_A5B_PROF` / `SCR_A5C_BP_PROFILE`) stays **opt-in** and is not forced by default-on indexed XF.

## Old vs new path

**Legacy (env=`0` or DL recording):**

`SDK → FIFO opcode+word → LoadIndexedXF → GX_ApplyIndexedXf → xfmem / NativeRender`

**A83 default:**

`SDK → GfxNativeIndexedXfCmd → EnqueueXfIdx (typed ring) → GX_ApplyIndexedXf → xfmem / NativeRender`

**FIFO/DL for the same opcodes:**

`0x20/0x28 bytes → LoadIndexedXF unpacks into the same logical fields → GX_ApplyIndexedXf`

Canonical apply remains one function; no second XF state machine.

## Eliminated on the direct path

- Per-call FIFO encode of opcode + BE32 word (**5 bytes** skipped via `GX_FifoSkipPipeBytes`)
- Matching FIFO decode of those bytes on the GPU thread for adapted SDK calls
- Redundant empty `Render_Flush` / identical dirty / consecutive-decode / tex-decode work covered by A5h–A5k (when default-on)

## Compatibility that remains (required)

- Display-list **recording** → `PPC_ORIGINAL` (must emit real FIFO bytes into RAM)
- Tex / Light indexed XF (`0x30` / `0x38`) — A85 typed cmd + FIFO/DL decode (no SDK writers)
- Typed-ring full → SDK falls back to FIFO
- Imm XF, BP/TEV, draws, EFB/XFB — unchanged layers
- `g_gx` until seal into `NativeDrawPacket` / frame commands

## State ownership and ordering

- Typed commands ordered by `afterFifoW` against **decoded** FIFO bytes (A84 interleaved drain; not ring-publish-only)
- Guest matrix arrays read at **apply** time from CP base/stride after prior CP writes in the same batch are decoded
- Draw packets still seal XF from `g_gx` at submission (A7a+)
- A5l sticky + A81 `InvalidateStickyDesc` after EFB-copy unchanged
- See `docs/A84_INDEXED_XF_MATRIX_ROUTING.md` for the A83→A84 transform-corruption fix

## Tests

- `scr_a83_native_indexed_xf_path_test` — direct↔FIFO command equivalence, seal, ordering, fallbacks, default-on anchors
- Existing `scr_a5g`–`scr_a5k` + `scr_a81_*` regression

## Performance measurement (RTX 3080, CachyOS)

Method: `tools/a83_tr1_bench.sh` with `tools/a5q_tr1_enter.txt`, A5a–A5e + prof on both arms; family forced off (`legacy`) vs process defaults (`default`). Compare nearest `A5e-present` samples at **fifoIn ≈ 80 Mi**.

| Arm | fifoIn | idxXf | xfIdx ms | flushMs | flushSkip | avoided |
|-----|-------:|------:|---------:|--------:|----------:|--------:|
| legacy (family=0) | 79 915 504 | 0 | 348.8 | 219.0 | 0 | 6 799 530 |
| default (A83) | 79 764 717 | 8 243 | 243.6 | 156.1 | 503 640 | 6 725 571 |

- Inclusive `xfIdx` **−30%**; A5i `flushMs` **−29%** at matched FIFO ingress.
- Direct path: **8 243** Pos/Nrm idx SDK calls → typed ring (**≈41 KiB** opcode+word not encoded; 5 B × calls).
- `flushSkip` active under default playback; legacy had 0.
- Title `unique_xfb` ≈ 57–60 on default arm; guest VI ≈ 60. No whole-game FPS claim.

Outdoor verify (`out/a83_outdoor/`, ~200 s, `SCR_A7Z_NO_OVERLAY=1`): A5g–A5k logged default-on; `stg110` outdoor_sec ≈ 60; `unsup=0`; A81 late outdoor black-rect **0/101** (`xfb_since_stage≥600`).

Native Windows GPU: **UNVERIFIED**.

## Related docs

- `docs/A5G_NATIVE_INDEXED_XF_ADAPTERS.md` (updated defaults)
- `docs/A5H_*` … `docs/A5K_*`
- `docs/A81_OUTDOOR_BLACK_RECTANGLE.md`, `docs/A82_OUTDOOR_VISUAL_SIGNOFF.md`
