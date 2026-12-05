# A109 — Native draw sealing and Imm XF flush overhead

## Summary

A108 left Imm XF wall time dominated by required `Render_Flush` (~90% of staged Imm XF). A109 audited whether sealed `NativeDrawPacket` / `FrameCommand` ownership allows delaying Vulkan Execute while preserving XF S0/S1 ordering.

**Verdict:** deferred Execute is **not** safe under the current A7r Sync model. Packets borrow a single shared XF snapshot (`s_xfSnap`) and a 2-slot geometry arena; a later seal overwrites earlier packet state. A7r remains Record→Execute immediate.

**Shipped optimisation (default-on):** `SCR_A109_XF_SEAL_REUSE` — `SealXf` skips `memcpy` into `s_xfSnap` when the batch’s XF source pointer and `xfGeneration` match the last sealed snap (common for consecutive draws / Imm XF barriers under unchanged transform). A7r Sync Execute unchanged.

Matched ~80 Mi TR1 RTX: **xfImmMs −4.5%**; **~65%** XF snap memcpys eliminated (`reusePct≈65.3%`).

## A108 flush cost breakdown

Instrumented `NativeRender_SubmitDraw` exclusive stages:

| Stage | Counter | Observation |
|---|---|---|
| Geometry + XF + mat/pipe seal | `submitSealNs` | Large; includes XF memcpy when gen changes |
| Packet assemble | `submitAssembleNs` | Moderate |
| Frame RecordDraw | `submitRecordNs` | Small |
| VkGx_ExecuteFrameCommand | `submitExecNs` | Largest single slice of SubmitDraw |

Imm XF `flushMs` is the guest barrier when pending geometry precedes a mutate — not removable without changing semantics.

## Why deferred execution is unsafe

Proven in `scr_a109_xf_seal_reuse_test` / `scr_a109_draw_state_isolation_test`:

1. `NativeDrawPacket.xfmem` points at the shared `s_xfSnap` after seal.
2. A later seal with new generation overwrites `s_xfSnap`.
3. Any deferred Execute reading the old packet pointer observes **S1**, not **S0**.
4. Geometry uses only two sealed slots — a third seal recycles storage.
5. `native_render.h` documents Sync lifetime: packet consumed before the next seal overwrites its slot.

Owning per-packet XF/geom copies + expanding arenas would be a larger A7r contract change; out of scope for A109 (would need an explicit architecture milestone).

## Seal vs Execute (retained contract)

| Phase | Behaviour |
|---|---|
| Seal | Convert pending batch → immutable packet fields + shared snap pointers |
| Record | Append ordered `FrameCommand::Draw` |
| Execute | **Immediate** `VkGx_ExecuteFrameCommand` (A7r Sync) |

Guest-visible completion boundaries unchanged: EFB copies, XFB present, fence-backed retirement, PE/VI waits. No background submit thread.

## XF semantics preserved

- Draw sealed under generation G keeps snap contents for Sync Execute before the next seal.
- Imm XF still flushes pending geometry **before** `WriteWords` (A104/A107/A108).
- A86 `NativeTransform` remains authoritative; `g_gx.xfmem` is not an execution source.
- A107 identical early-out and A108 fused BE/Forced write retained.

## Resource lifetime / backpressure

No new pending-command queue. Lifetime still `NativeLifetime` + fence epochs. Tests model backpressure drain-without-discard for a hypothetical sealed queue (`scr_a109_resource_lifetime_test`, `scr_a109_ordered_boundaries_test`).

## Tests

| Test | Coverage |
|---|---|
| `scr_a109_xf_seal_reuse_test` | Real `SealDrawBatch` reuse + shared-snap overwrite hazard |
| `scr_a109_draw_state_isolation_test` | S0/S1 owned copies; Sync SubmitDraw |
| `scr_a109_ordered_boundaries_test` | Draw/XF/clear/EFB/XFB ordering + Sync model |
| `scr_a109_resource_lifetime_test` | Fence retire; no discard |
| `scr_a109_fifo_typed_xf_ordering_test` | A84/A107/A108 + reuse same-gen |
| `scr_a109_defaults_on_test` | Default-on parse |

Regression: A109–A101, A99, A98, A97, A94–A93, A86, A81, A5g–A5p, A7a (available bins). A5q CLOSED preserved.

## Runtime

See `out/a109_repro/MEASURE.md`. Env: `SCR_A109_XF_SEAL_REUSE=0` restores always-memcpy SealXf.

## Limitations

- Does not remove required Imm XF Flush barriers.
- Does not batch Vulkan submissions across draws.
- VI/XFB softlock intermittent (unchanged).
- Native Windows Vulkan / iGPU **UNVERIFIED**.
