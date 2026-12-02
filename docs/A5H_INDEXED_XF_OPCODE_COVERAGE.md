# A5h — Indexed XF Opcode Coverage

## Families

| Opcode | CP array | Typical payload | SNCP8P SDK writer | A5 adapter |
|---|---:|---|---|---|
| `0x20` | 12 | 12 floats (pos mtx) | `GXLoadPosMtxIndx@8036EE60` (`fn_8036EE60`) | A5g `SCR_A5G_DIRECT_INDEXED_XF` |
| `0x28` | 13 | 9 floats (nrm 3×3) | `GXLoadNrmMtxIndx3x3@8036EEF0` (`fn_8036EEF0`) | A5g `SCR_A5G_DIRECT_INDEXED_XF` |
| `0x30` | 14 | tex mtx (indexed) | **none in SNCP8P DOL/SDK** | **A85** typed cmd + FIFO/DL (no PPC_OVERRIDE) |
| `0x38` | 15 | light object (indexed) | **none in SNCP8P DOL/SDK** | **A85** typed cmd (`op38=0` in gameplay) |

Array slot mapping from FIFO decode: `12 + ((op >> 3) & 3)`.

## Audit method

- Read-only decomp `/home/volt/Decomp/sonic2010-sncp8p`.
- Confirmed `fn_8036EE60` / `fn_8036EEF0` write FIFO opcodes `0x20` / `0x28` to `0xCC008000`.
- No `GXLoadTexMtxIndx` / `GXLoadLightObjIndx` (or equivalent) writers that emit `0x30` / `0x38` in the GX SDK region.
- Recomp `game_addrs.inc` registers only Pos/Nrm Indx for indexed XF.
- Runtime profiling (TR1 explore, A5g on): `fifoIdxOp38=0`; **`fifoIdxOp30` is non-zero and DL-resident** (≈ equal to `0x20`/`0x28` in sampled DLs). So texture-matrix indexed loads exist inside display lists even though there is no SNCP8P SDK `GXLoadTexMtxIndx` writer to override. They remain FIFO-decoded; A5h playback opts apply to them.

## `SCR_A5H_DIRECT_INDEXED_XF_EXT`

- A85: default **ON** (`=0` disables).
- Enables typed enqueue for CP arrays 14/15 via `GfxNative_MakeTexMtxIndx` / `MakeLightObjIndx` / `EnqueueIndexedXfCmd`.
- **No `PPC_OVERRIDE`** — SNCP8P has no `GXLoadTexMtxIndx` / `GXLoadLightObjIndx` writers; guest `0x30` is DL-resident FIFO.
- Semantics from libogc / Revolution `GX_LoadTexMtxIdx` / `GX_LoadLightObjIdx` (see `docs/A85_INDEXED_TEX_LIGHT_XF.md`).

## Shared apply

All paths (FIFO decode, A5g/A85 typed `XfIdx`) call `GX_ApplyIndexedXf` → canonical `g_gx.xfmem` + `Render_OnXF(..., indexed=true)`.

## Rejected candidates

| Candidate | Reason |
|---|---|
| Invented SNCP8P `PPC_OVERRIDE` for `0x30`/`0x38` | No SDK entry point / calling convention in DOL |
| DL JIT / rewrite to skip FIFO decode | Rejected since A5h (asset-resident commands) |

A5g Pos/Nrm behaviour and default remain unchanged.
