# A97 — Native BP State Ownership

## Status

**Shipped on `main`.** `NativeBP` owns the BP register file and maintains typed material/pipeline semantic state as BP writes are processed. `CaptureMaterialSnapshot` and Flush pipeline capture consume that state (plus A94 XF regs). `g_gx.bp` / `g_gx.bpMaskValue` are compatibility mirrors. A94–A87, A86 XF mem, A93 indexed XF, A92 vertex snapshot, A81, A5l–A5p, A5q CLOSED preserved. Native Windows Vulkan **UNVERIFIED**.

## Pre-A97 model

```
FIFO / DL / typed Imm BP → GX_ApplyBpWord → g_gx.bp[]
Flush → CaptureMaterialSnapshot / CaptureStateSnapshot decode live g_gx.bp
```

## Native BP architecture

`runtime/render/native_bp.{h,cpp}`:

| API | Role |
|---|---|
| `regs[0x100]` | Authoritative BP words |
| `ApplyWord(word)` | Mask (0xFE), partial write, mirror, semantic update |
| `ForceReg` | Konst revert (`Render_OnBP`) |
| `FillMaterialBpFields` | Copy write-time TEV/GEN_MODE/alpha/fog/pixel fields |
| `PipelineSnap` | Live typed `StateSnapshot` (A91 schema) |
| `Reset` / `SyncFromMirror` | Init / isolation bulk restore |

### Register write / mask

Same guest semantics as pre-A97 `GX_ApplyBpWord`: mask consumed once, `(old & ~mask) | (val & mask)`, identical ordinary writes may nop at the shadow layer. Semantic decode runs when the stored value changes.

### Semantic families (updated at write)

| Family | BP regs | Native state |
|---|---|---|
| GEN_MODE | `0x00` | texgens, chans, tev/ind counts, cull → pipeline |
| TEV comb | `0xC0–0xDF` | `colorComb` / `alphaComb` |
| TEV ind | `0x10–0x1F` | `tevInd` |
| TEV order | `0x28–0x2F`, `0x27` | `tevOrder` / `indOrder` |
| KSEL | `0xF6–0xFD` | `ksel` |
| Alpha / ZTex / fog | `0xF3`, `0xF5`, `0xF1`, `0xE8` | `alphaFunc`, `zTexType`, `fogType` |
| Pixel / dst-alpha | `0x43`, `0x42` | `pixelFormat`, `dstAlphaEnable` |
| Blend / depth | `0x41`, `0x40` | `StateSnapshot` via `CaptureStateSnapshot` |

Other BP regs (scissor, EFB copy, tex image, PE tokens, …) remain in the native register file for guest side effects / Flush utilities via `NativeBP::Reg`, without material IR fields.

## Writers

All converge on `NativeBP::ApplyWord` through `GX_ApplyBpWord`:

- FIFO / display-list `LoadBP`
- Typed Imm `ApplyBp`
- `GX_Init` → `NativeBP::Reset`

Ordering with Flush-before-write and A84 FIFO/typed XF unchanged.

## Snapshot capture (no live `g_gx.bp` decode)

| Capture | Source |
|---|---|
| Material | `FillMaterialBpFields` + `NativeTransform::Reg*` (XF) + batch components |
| Pipeline | `NativeBP::PipelineSnap()` (or re-capture when `g_dbgNoDepth` remasks Z) |

Snapshots are value-copied onto the draw batch; later BP writes cannot mutate a sealed draw.

## Compatibility mirror

`ApplyWord` / `ForceReg` / `Reset` update `g_gx.bp`. `SyncFromMirror` after isolation bulk `g_gx = …` (`a2c`). Diagnostic tools (`a2b`, `a3u`) may still read the mirror.

## Remaining `g_gx.bp` references

| Class | Location |
|---|---|
| Mirror maintenance | `native_bp.cpp` |
| Isolation sync | `a2c` `SyncFromMirror` |
| Diagnostics | `a2b_fifo_archive`, `a3u_player_composite` |
| Comments / docs | shadow headers, logs |
| Unmigrated normal material/pipeline capture | **none** |

Flush still uses `NativeBP::Reg` for scissor, EFB clear, tex image, PS constants — not material/pipeline IR decode from the mirror.

## Tests / builds

`scr_a97_*` (19). Regression A97 + A94–A87 + A81 + A83–A86 + A7f–A7j + A5g–A5p. Linux + MinGW + Wine OK.

## Runtime (RTX 3080)

Evidence: `out/a97_repro/` (`outdoor/run.log`, `logs/`, `MEASURE.md`).

- `--vk-smoke` OK
- TR1 enter hung ~1201 XFB / watchdog (before `shots-start` / outdoor) — known Tropical Resort XFB liveness; **not** fixed in A97
- `unsup=0` `a7tAttMiss=0` `a87GxFb=0` `a87IrSkip=0`; `A97-present` `bpInvalid=0` `semanticUp≈138k` `matCap/pipeCap≈298k`
- Outdoor A81 black-rect: not collected (pre-shot hang)
- Native Windows Vulkan **UNVERIFIED**

## Measurement

See `out/a97_repro/MEASURE.md`. BP semantic decode moved to write path (`semanticUpdates`); Flush material/pipeline capture copies native state (`matCap` / `pipeCap`). No whole-game FPS claim.
