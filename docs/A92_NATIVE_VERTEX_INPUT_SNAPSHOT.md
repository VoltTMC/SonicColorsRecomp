# A92 — Native Vertex Input Snapshot

## Status

**Shipped on `main`.** Per-draw `NativeVertex::InputSnapshot` seals guest CP/VAT-resolved `VertexLayout`, CP array base/stride EAs, and XF default matrix indices at `Render_Draw`. `DecodeInto` / `VertexLoader_DecodePacked` consume the snapshot only — no live `g_gx.cp[CP_ARRAY_*]` or `XF_MATINDEX_*` reads during decode. `NativeVertex::Layout` remains the sole packed host layout (A7g/A7h). A7i direct packed path retained. Win Vulkan **UNVERIFIED**.

## Pre-A92 path

```
FIFO/SDK → GX_ComputeLayout (VCD/VAT → VertexLayout by value)
  → Render_Draw(layout)
  → DecodeInto: still read g_gx.cp ARRAY_BASE/STRIDE + xfregs MATINDEX every decode
  → packed NativeVertex::Layout stream → seal → NativeDrawPacket → Vulkan
```

VCD/VAT were already value-snapshotted via `VertexLayout`. The remaining mutable dependency was indexed-array fetch + default matrix indices.

## A92 path

```
FIFO/SDK → GX_ComputeLayout / FromWords → VertexLayout
  → VertexLoader_CaptureInputSnapshot(vat, layout)  // CP arrays + XF mtx defaults
  → sealed InputSnapshot
  → VertexLoader_DecodePacked(snap, …) / Decode(snap, …)
  → NativeVertex::Layout + sealed geom → packet → Vulkan
```

## InputSnapshot fields

| Field | Source / meaning |
|---|---|
| `layout` | VCD/VAT-resolved attribute modes/formats/shifts (`VertexLayout` value) |
| `arrayBaseEa[12]` | CP `ARRAY_BASE` guest EAs (PhysPtr at decode) |
| `arrayStride[12]` | CP `ARRAY_STRIDE` |
| `defaultMtx[9]` | XF_MATINDEX_A/B (6-bit indices) |
| `vat`, `sealed`, `schemaVersion` | capture metadata |

`NativeVertex::Layout` continues to describe packed host presence/stride/offsets after conversion — not duplicated into the snapshot.

## Capture / isolation

Capture runs at the start of `Render_Draw` (after FIFO/SDK delivered the draw’s `VertexLayout`). Later CP/XF writes do not alter in-flight decode. Guest vertex array *bytes* remain in guest memory (EA sealed; contents not copied into the snapshot).

`GX_ComputeLayoutFromWords` + `CaptureInputSnapshotFromParts` provide SDK/FIFO equivalence without live `g_gx` for tests.

## Final GX-boundary audit

| Location | Status |
|---|---|
| `VertexLoader_CaptureInputSnapshot` | **Reads** CP_ARRAY_* + XF_MATINDEX_* once |
| `DecodeInto` | **No** `g_gx` — uses `in.arrayBaseEa` / `in.defaultMtx` / `in.layout` |
| Vulkan | Sealed `NativeVertex::Layout` + packed buffers only (source audit) |
| Indexed XF (`GX_ApplyIndexedXf`) | Still reads CP arrays for XF payload — unrelated to vertex fetch |
| A3u player-only mid | Uses `inputSnap.defaultMtx[0]` after capture |

Compatibility still interprets guest GX at the draw boundary. Vulkan and decode consume sealed native/snapshot state only. The renderer is **not** fully GX-independent.

## Tests / builds / evidence

`scr_a92_*` (10). Regression A91–A87, A81, A83–A86, A7f–A7j, A5g–A5p OK. MinGW + Wine A92 OK.  
RTX 3080: `--vk-smoke` OK; TR1 `stg110` outdoor ~74s under `out/a92_repro/` (`unsup=0`, `a7tAttMiss=0`, `a87GxFb=0`, `a87IrSkip=0`, A81 black-rect 0/172). See `out/a92_repro/MEASURE.md`. No whole-game FPS claim. Native Windows Vulkan **UNVERIFIED**.
