# A94 — Native XF Register Ownership

## Status

**Shipped on `main`.** `NativeTransform` owns the XF register file (guest `0x1000–0x10FF`). Writers and normal runtime consumers use typed native accessors. `g_gx.xfregs` is a compatibility mirror only. A86 XF memory, A93 indexed-XF execution, A92 vertex snapshot, A5l–A5p, A81, A5q CLOSED preserved. Native Windows Vulkan **UNVERIFIED**.

## Pre-A94 model

```
FIFO / typed Imm XF addr≥0x1000 → g_gx.xfregs[addr-0x1000]
Flush / CaptureMaterial / FillVS / CaptureInputSnapshot → read g_gx.xfregs
XFFloat(≥0x1000) → g_gx.xfregs
```

A86 already owned XF **memory** (`WriteWords` / `FloatMem`). Registers remained on `g_gx`.

## Native register store

`runtime/render/native_transform.{h,cpp}`:

| API | Role |
|---|---|
| `regs[0x100]` | Authoritative register words |
| `WriteRegWords(absAddr, count, words)` | Validate `[0x1000,0x1100)` range; write + mirror |
| `Reg` / `RegFloat` / `RegAbs` / `RegWordMem` | Typed reads |
| `ResetRegs` | Zero native + mirror (`GX_Init`) |
| `SyncRegsFromMirror` | Isolation bulk `g_gx` restore → native |

XF memory APIs (`WriteWords`, `FloatMem`) unchanged and distinct.

### Register ranges used by the game

| Index | Symbol | Consumers |
|---|---|---|
| `0x0A–0x0D` | AMBIENT/MATERIAL | FillVSConstants colours |
| `0x0E–0x11` | COLORn/ALPHAn CNTRL | MaterialSnapshot channels |
| `0x12` | DUALTEX | MaterialSnapshot |
| `0x18–0x19` | MATINDEX_A/B | InputSnapshot default mtx |
| `0x1A–0x1F` | VIEWPORT (6) | Flush viewport, FillVS/PS depth/fog |
| `0x20–0x26` | PROJECTION (6+type) | FillVSConstants / draw log |
| `0x40–0x47` | TEXMTXINFO | MaterialSnapshot texgen |
| `0x50–0x57` | POSTMTXINFO | MaterialSnapshot (dual tex) |

Invalid absolute addresses bump `regInvalid` and are rejected (no silent wrap).

## Writers

| Path | Behaviour |
|---|---|
| FIFO/DL `LoadXF` (`0x10`) | `WriteWords` / `WriteRegWords` by address |
| Typed Imm `ApplyXf` | same |
| `GX_Init` | `ResetRegs` + zero XF mem |

Ordering unchanged: `Render_Flush` before Imm XF; A84/A93 indexed path untouched.

## Consumers (migrated)

| Consumer | Before | After |
|---|---|---|
| `CaptureMaterialSnapshot` | `g_gx.xfregs` | `NativeTransform::Reg` |
| `FillVSConstants` | `g_gx.xfregs` / XFFloat | `RegWordMem` / `Reg` / XFFloat→native |
| Flush viewport / FillPS | XFFloat | XFFloat → `Reg` |
| `VertexLoader_CaptureInputSnapshot` | `g_gx.xfregs[MATINDEX_*]` | `Reg` |
| `XFFloat` | mirror | `WordMem` / `Reg` |
| Draw debug log | `g_gx.xfregs[PROJECTION+6]` | `Reg` |

Vulkan never read `g_gx.xfregs` (sealed constants only).

## Compatibility mirror

`WriteRegWords` always updates `g_gx.xfregs`. Diagnostic tools may still observe the mirror. Isolation (`a2c`) bulk-assigns `g_gx` then calls `SyncRegsFromMirror()`.

## Ordering / snapshots

- Imm XF reg writes still Flush-before-write (same guest point).
- Draw seal copies projection/viewport/material from native regs at Flush (same observation point).
- A84 interleaved FIFO/typed + A93 Resolve→Execute→WriteWords unchanged.
- Later reg writes cannot alter already-copied sealed constants / InputSnapshot mtx.

## Remaining `g_gx.xfregs` references

| Class | Location |
|---|---|
| Mirror maintenance | `WriteRegWords`, `ResetRegs` |
| Isolation sync | `SyncRegsFromMirror` / `a2c` after `g_gx = …` |
| Struct field | `GXState::xfregs` declaration |
| Unmigrated normal runtime | **none** |

## Tests

`scr_a94_*` (17). Regression A94 + A93–A87 + A81 + A83–A86 + A7f–A7j + A5g–A5p.

## Runtime (RTX 3080)

Evidence: `out/a94_repro/` (`outdoor/`, `menus/`, `logs/`, `MEASURE.md`).

- `--vk-smoke` OK
- XFB-paced TR1 enter → `stg110` outdoor (~45s outdoor / xfb≈5190 before hang; thread dumps, same class as A93 hang)
- Counters: `unsup=0` `a7tAttMiss=0` `a87GxFb=0` `a87IrSkip=0` `compatApply=0` `a7uGxCompat=0`
- A81 black-rect late (`xfb_since_stage≥400`): **0/77**
- Device lost: none
- Native Windows Vulkan **UNVERIFIED**

## Builds / tests

- Linux: 17/17 `scr_a94_*`; regression 130/130 (A93–A87, A81, A83–A86, A7f–A7j, A5g–A5p)
- MinGW link + Wine 17/17 `scr_a94_*.exe` (+ key A93)

## Measurement

See `out/a94_repro/MEASURE.md`. Mirror update is a single word store per written register (same class as A86 xfmem mirror). Present log includes `A94-present: regWrites/regWords/regReads/regInvalid/...`. No whole-game FPS claim.
