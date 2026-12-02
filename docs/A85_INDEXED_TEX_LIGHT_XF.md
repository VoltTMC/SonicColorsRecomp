# A85 — Native Indexed XF Extension: Texture and Lighting Matrix Operations

## Status

**Shipped on `main`.** `SCR_A5H_DIRECT_INDEXED_XF_EXT` default **ON**. A84 mixed-stream ordering retained. A5q remains **CLOSED**. Win Vulkan **UNVERIFIED**.

## Audit / family selection

| Opcode | CP array | SNCP8P SDK writer | Runtime (TR1 outdoor, A84) |
|---|---:|---|---|
| `0x20` / `0x28` | 12 / 13 | `GXLoadPosMtxIndx` / `GXLoadNrmMtxIndx3x3` | A83 typed direct |
| `0x30` | 14 | **none** in DOL / `game_addrs` | ≈ equal to `0x20`/`0x28`, **100% DL-resident** |
| `0x38` | 15 | **none** | **`op38=0`** |

- DOL scan: no gather writers emitting XF indexed `0x30`/`0x38` (CP `0x30` MATINDEX_A is unrelated).
- A5H already rejected inventing SDK adapters; A85 does **not** add `PPC_OVERRIDE` for non-existent symbols.
- Highest remaining indexed-XF volume is DL `0x30`. FIFO **encode** cannot be removed without DL rewrite/cache (rejected since A5h). FIFO **decode** already shares `GX_ApplyIndexedXf` with A5h/j/k opts.

**Choice:** formalise Tex/Light as first-class typed banks (`GfxNativeIndexedXfCmd` + Make/Enqueue/Apply), default-on EXT, keep guest path as FIFO/DL → same cmd fields → canonical apply. No fake SDK migration.

## Semantics (libogc / Revolution)

```
GX_LoadTexMtxIdx(index, texIdx, type):
  op=0x30, array=14
  size = (type==GX_MTX2x4) ? 8 : 12
  addr = (texIdx < 0x40) ? texIdx*4 : 0x500+(texIdx-0x40)*4

GX_LoadLightObjIdx(index, litId):
  op=0x38, array=15, size=16, addr=0x600|(litId<<4)
```

Payload: guest `CP_ARRAY_BASE[array] + index * stride`, BE words → `xfmem`.

## Paths

| Path | Flow |
|---|---|
| **Typed (host / tests)** | `MakeTexMtxIndx` / `MakeLightObjIndx` → `GfxNative_EnqueueIndexedXfCmd` → A84 `ProcessFifoAndTyped` → `GX_ApplyIndexedXf` |
| **FIFO / DL (game)** | `RunCommands` → `MakeIndexedXfFromFifo` → `GfxNative_ApplyIndexedXfCmd` → same apply |
| **DL record** | unchanged FIFO bytes |

## Ordering

Reuses A84 only: `s_fifoDecodedW`, typed `afterFifoW`, `ProcessFifoAndTyped`. No second scheduler.

## Defaults

- `SCR_A5H_DIRECT_INDEXED_XF_EXT` default ON (`=0` disables tex/light typed enqueue).
- A5g–A5k, A5l–A5p, A81 sticky unchanged; A5q closed.

## Tests

`scr_a85_*` (texture/light equivalence, banks, payload, mixed ordering, ring, fallback, DL, draw snapshots).

## Measurement note

Guest `0x30` remains DL FIFO decode (no SDK encode to avoid). Typed path removes 5 FIFO bytes **per host enqueue** when used; outdoor `directIdxTex`/`directIdxLight` stay ~0 unless a future SDK appears. Do not claim whole-game FPS from this milestone.

## Runtime (RTX 3080, TR1 enter, ~100s)

- Log: `out/a85_repro/outdoor/run.log`; shots under `out/a85_repro/outdoor/`
- `A85/A5h: DIRECT_INDEXED_XF_EXT=1 (default)` logged
- End sample: `op20/28/30` ≈937k/936k/935k, `op38=0`, `fifoIdxTop=0`; `idxTex=0` `idxLight=0` `fallback=0`
- `unsup=0` `a7tAttMiss=0`; content-frame A81 black-rect **0** (one near-black transition frame excluded)
- Visual: menus, area map, Tropical Resort Act 1 outdoor — models/lighting/texgen OK
- Win Vulkan **UNVERIFIED**. A5q remains CLOSED.
