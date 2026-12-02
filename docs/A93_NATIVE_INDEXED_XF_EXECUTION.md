# A93 — Native Indexed-XF Execution (Texture / Light)

## Status

**Shipped on `main`.** Texture-matrix (`0x30` / array 14) and light-object (`0x38` / array 15) indexed XF execute from resolved typed commands through `NativeTransform::WriteWords`. A84 ordering, A85 typed banks (EXT default-on), A86 transform ownership, A92 vertex snapshot, A5l–A5p, A81, A5q CLOSED preserved. Native Windows Vulkan **UNVERIFIED**.

## A83–A86 evolution

| Milestone | Role |
|---|---|
| A83 | Typed Pos/Nrm indexed XF (`GfxNativeIndexedXfCmd`); shared apply |
| A84 | `s_fifoDecodedW` + `ProcessFifoAndTyped` — CP base/stride before typed apply |
| A85 | Typed Tex/Light banks formalised; still applied via `GX_ApplyIndexedXf` |
| A86 | `NativeTransform::WriteWords` authoritative XF store; `g_gx.xfmem` mirror |

A85 left Tex/Light on the same apply entry that re-read live `g_gx.cp` inside `GX_ApplyIndexedXf`. A93 removes that compatibility entry from the normal path.

## Remaining pre-A93 compatibility decode

`GfxNative_ApplyIndexedXfCmd` / typed `ApplyXfIdx` called `GX_ApplyIndexedXf`, which:

1. Read `CP_ARRAY_BASE[array]` / `CP_ARRAY_STRIDE[array]` from mutable `g_gx.cp`
2. Computed `guestEa = base + index * stride`
3. BE-decoded guest words → `NativeTransform::WriteWords`

Step 1–2 were the residual “compatibility decode” for Tex/Light (and Pos/Nrm shared the same entry). XF ownership was already native (A86).

## Semantics (unchanged guest formats)

### Texture matrix (`GX_LoadTexMtxIdx` / FIFO `0x30`)

| Field | Value |
|---|---|
| CP array | 14 |
| `size` | 12 (`GX_MTX3x4`) or 8 (`GX_MTX2x4`) |
| `xfAddr` | `texIdx*4` if `texIdx < 0x40`, else `0x500+(texIdx-0x40)*4` |
| Source | `CP_ARRAY_BASE[14] + index * CP_ARRAY_STRIDE[14]` |
| Payload | BE float words → host endian XF words |

### Light object (`GX_LoadLightObjIdx` / FIFO `0x38`)

| Field | Value |
|---|---|
| CP array | 15 |
| `size` | 16 |
| `xfAddr` | `0x600 \| (litId << 4)` (`litId` 0..7) |
| Source | `CP_ARRAY_BASE[15] + index * CP_ARRAY_STRIDE[15]` |
| Payload | BE words → host endian XF words |

Layouts are **not** interchangeable; banks keep distinct size/addr rules.

## Native execution representation

`GfxNativeIndexedXfCmd` extended with resolved CP observation:

```
op, array, index, size, xfAddr          // command fields (enqueue / FIFO unpack)
arrayBase, stride, guestEa, cpResolved  // filled by ResolveIndexedXfCp at apply
```

Path:

```
SDK / FIFO / DL
  → Make* / MakeIndexedXfFromFifo
  → EnqueueIndexedXfCmd | LoadIndexedXF → ApplyIndexedXfCmd
  → ResolveIndexedXfCp          // after A84 watermark
  → ExecuteIndexedXfNative
  → GX_ExecuteIndexedXfResolved // guest BE read → WriteWords
```

`GX_ApplyIndexedXf` remains a **compat/oracle** wrapper (Resolve + Execute + `idxXfCompatApply++`). Normal FIFO/typed paths do **not** call it.

## CP state and guest-memory observation timing

| When | What |
|---|---|
| Enqueue | Metadata only (`array`, `index`, `size`, `xfAddr`, `afterFifoW`) — **no** CP snapshot, **no** guest copy |
| A84 drain | Preceding FIFO CP base/stride decoded first |
| Apply / Resolve | Observe `g_gx.cp` into `arrayBase` / `stride` / `guestEa` |
| Execute | `PhysPtr(guestEa)` BE read → `NativeTransform::WriteWords` |

Intervening guest writes between enqueue and execute remain architecturally visible (same as pre-A93).

## A84 ordering guarantees (intact)

- `s_fifoDecodedW` + interleaved `ProcessFifoAndTyped`
- Typed indexed XF observes preceding FIFO CP base **and** stride changes
- Later FIFO CP updates do not leak into earlier typed cmds
- Relative order of overlapping XF writes preserved
- No re-encode of typed cmds as FIFO bytes; Record→Execute stays synchronous

## `NativeTransform::WriteWords` ownership

Unchanged from A86:

- Sole authoritative XF-memory writer for Imm + indexed paths
- Mirrors into `g_gx.xfmem` for compat/debug only
- Vulkan / Seal consume `FloatMem()` / sealed snapshots — not live `g_gx`

Pos/Nrm indexed behaviour uses the same Resolve→ExecuteNative path (shared executor; no semantic change).

## GX-boundary audit (indexed XF)

| Family | Typed enqueue | Normal execute | Still needs live `g_gx.cp`? |
|---|---|---|---|
| Pos (12) / Nrm (13) | A83 | Resolve + ExecuteNative | Only at Resolve (ordered apply) |
| Tex (14) / Light (15) | A85 EXT | Resolve + ExecuteNative | Only at Resolve (ordered apply) |

| Question | Answer |
|---|---|
| Compat decoder on normal path? | **No** — `GX_ApplyIndexedXf` not called |
| All XF writes via `WriteWords`? | **Yes** (indexed + Imm) |
| Vulkan live GX transform? | **No** |
| Material / pipeline / vertex snapshots | Still translate guest GX at Flush/Draw (legitimate boundary) |

## Tests

`scr_a93_*` (20): tex/light native execution, CP resolve, EA, endian/bounds, XF destinations, direct≡FIFO, interleaved base/stride, no later leak, overlapping order, guest mutation timing, WriteWords authority, mirror-only, no-compat normal path, diagnostics, A84/A85/A86 regressions, Vulkan no-live-GX.

Regression: A93 + A92–A87 + A81 + A83–A86 + A7f–A7j + A5g–A5p (Linux). A5q remains CLOSED.

## Runtime (RTX 3080)

- Evidence: `out/a93_repro/` (`outdoor/run.log`, shots, `logs/black_rect.txt`, `MEASURE.md`)
- `--vk-smoke`: RTX 3080, 60 clear frames (mailbox)
- TR1 enter windowed: `stg110` outdoor_sec≈94.5; `unsup=0` `a7tAttMiss=0` `a87GxFb=0` `a87IrSkip=0`
- A93 counters: `nativeApply≈17.7M` `nativeTex≈3.42M` `nativeLight=0` `compatApply=0`
- A81 black-rect **0/176** late outdoor (`xfb_since_stage≥400`)
- Late outdoor frames mean luma ~109 (content present)
- Native Windows Vulkan **UNVERIFIED**

## Measurement

See `out/a93_repro/MEASURE.md`. Compat-entry removed from normal path (`compatApply=0`); CP resolve cost relocated to explicit Resolve (~403 ms cumulative over the run). No whole-game FPS claim.

## Remaining GX compatibility

- Flush/Draw still lower BP/XF/VAT into material, pipeline, and vertex snapshots
- CP array base/stride still live guest protocol state (observed at ordered Resolve)
- `g_gx.xfmem` mirror for debug / `XFFloat` / isolation tools
- `xfregs` not migrated
