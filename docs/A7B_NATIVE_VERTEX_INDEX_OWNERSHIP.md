# A7b — Native Vertex and Index Ownership

**Date:** 2026-12-01  
**Baseline:** A7a `76263e6`  
**Scope:** Explicit host ownership of `GfxDrawBatch` vertex/index data. Sync submission unchanged.

## Audit (pre-seal)

```
GX FIFO / DisplayList → VertexLoader_Decode → renderer s_verts / s_indices
  → FlushVulkan: batch.verts/indices = s_verts.data() / s_indices.data()
  → NativeRender_SubmitDraw (A7a sealed XF only)
  → VkGx_Draw: CopyGeomBytes into host-visible VB/IB rings
  → (Sync) return → Flush clears s_verts/s_indices
```

| Stage | Storage | Problem |
|---|---|---|
| Loader | Guest FIFO/DL bytes → host `HostVertex` | Translate-once (OK) |
| `s_verts` / `s_indices` | FlushVulkan scratch vectors | Mutable; cleared after flush; batch only *referenced* them |
| Pre-A7b batch | Raw pointers into scratch | No contract that Vulkan sees immutable host-owned geom |
| `VkGx_Draw` | Copies to rings before return | Sync-safe in practice, but ownership was implicit |

`s_verts` was already host memory, but ownership was not sealed: mutation/reuse of Flush scratch during recording was not forbidden by API contract.

## Contract (A7b)

After `NativeRender_SealDrawBatch` / `SubmitDraw`:

- **Owner:** NativeRender ping-pong geom slots (`native_render.cpp`).
- **Mutability:** Snapshot is immutable for the slot lease; source may change freely.
- **Lifetime:** Valid until that slot is reused (seal N+2 with 2 slots). Sync `VkGx_Draw` must copy during `SubmitDraw` (already does) and must not retain sealed pointers after return.
- **Release:** Slot overwrite on later seal; no separate free API.
- **Sharing:** Two consecutive seals use distinct slots; intentional share is not exposed.
- **Vulkan:** May read sealed pointers only during `VkGx_Draw`; rings own GPU-visible bytes afterward.

Failed seals clear `verts`/`indices`/counts and increment `geomSealFails`; `SubmitDraw` returns false without calling `VkGx_Draw` with live source pointers.

## Representation

- Vertices: `HostVertex` array (same stride as loader / D3D / Vulkan input layout).
- Indices: `uint32_t` (loader-expanded); count/offset semantics unchanged.
- Cap: 64 MiB combined soft limit + overflow checks.

## Cost

One host memcpy of verts+indices per sealed draw (in addition to the existing ring upload). Not a claimed speedup; counters `a7bGeomSeal` / `a7bVertMiB` / `a7bIdxMiB` on the Vulkan status line.

## Evidence (RTX 3080, 2026-12-01)

| Check | Result |
|---|---|
| `--vk-smoke` | 60 frames on RTX 3080 |
| 35s unopt | `a7aSubmit=a7bGeomSeal=42932` @ 601 XFB; `a7bGeomFail=0`; `unsup=0` |
| Seal volume | ~23.4 MiB verts + ~1.1 MiB indices sealed (host snapshot memcpy) |
| Units | `scr_a7a_native_render_test` + `scr_a7b_geom_ownership_test` PASS (Linux + Wine MinGW) |

No performance win claimed vs A7a; A5q outdoor visual sign-off unchanged.
