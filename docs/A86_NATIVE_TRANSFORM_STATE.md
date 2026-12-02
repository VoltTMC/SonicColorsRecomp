# A86 — Native Transform State

## Status

**Shipped on `main`.** `SCR_A86_NATIVE_TRANSFORM` default **ON** (`=0` legacy Flush→`g_gx.xfmem`). A84 ordering, A85 typed idx, A5l–A5p, A81, A5q CLOSED preserved. Win Vulkan **UNVERIFIED**.

## Previous ownership

```
FIFO / typed XF → g_gx.xfmem write → Flush binds g_gx.xfmem → SealXf copies → Vulkan
```

Vulkan already consumed a sealed snapshot (A7a), but Flush still pointed at mutable Wii-shaped `g_gx.xfmem`.

## New ownership

```
FIFO / typed XF → NativeTransform::WriteWords (authority)
                 ↳ mirrors g_gx.xfmem (compat / debug only)
Flush → NativeTransform::FloatMem()
SealXf → sealed host snapshot
Vulkan → sealed floats only
```

### Authoritative representation

`runtime/render/native_transform.{h,cpp}`:

| Region | XF words | Role |
|---|---|---|
| Pos (+ shared low tex) | `0x000–0x3FF` | Vertex position / non-DTT tex matrices |
| Nrm | `0x400–0x4FF` | Normal matrices |
| Draw upload bank | `0x000–0x67F` | A4n SSBO size (lights/DTT included) |

Layout and element order match Revolution XF mem (host-endian words after BE decode).

### Writers

- `GX_ApplyIndexedXf` (FIFO/DL + typed idx drain)
- `LoadXF` / typed `ApplyXf` (Imm XF mem)
- Tex/Light indexed (`0x30`/`0x38`) and Imm Tex still go through the same XF mem writer when they touch `xfmem` — one store, no second Pos/Nrm bank

### Readers (draw hot path)

- `renderer` Flush binds `NativeTransform::FloatMem()` when enabled
- `NativeRender_SealDrawBatch` / `SealXf` copies into sealed slot
- `VkGx_DrawPacket` uploads sealed `packet.xfmem` — never live `g_gx`

### Remaining `g_gx.xfmem` use

| Consumer | Why |
|---|---|
| Compatibility mirror | Written by `WriteWords` so `XFFloat` / debug captures stay coherent |
| A1b/A1c/A2b/A3a/A3b/A3u debug & isolation | Opt-in tools; some still write `g_gx` under isolation |
| `xfregs` | Separate register file (viewport/projection/lights ctrl) — not migrated |

## Ordering

Unchanged A84: `s_fifoDecodedW` + `ProcessFifoAndTyped`. CP base/stride still in `g_gx.cp` (guest protocol).

## Tests

`scr_a86_*` suite (state, equivalence, Imm↔Idx, ordering, DL, bank index, snapshot isolation, vertex idx, no-legacy hot path).

## Runtime (RTX 3080)

- Evidence: `out/a86_repro/` (`outdoor/run.log`, shots, `MEASURE.md`)
- `A86: NATIVE_TRANSFORM=1 (default)` logged; A85 EXT still on
- `unsup=0` `a7tAttMiss=0`; content black-rect **0**
- Tropical Resort / menus visually OK (multi-object outdoor)
- Win Vulkan **UNVERIFIED**. A5q remains CLOSED.

## Measurement

See `out/a86_repro/MEASURE.md`. No whole-game FPS claim.
