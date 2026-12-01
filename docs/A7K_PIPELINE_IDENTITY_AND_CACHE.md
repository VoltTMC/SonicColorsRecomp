# A7k — Pipeline Identity and Cache

## Identity

- `Description` zero-filled before field assignment.
- Equality compares every pipeline-relevant field; shader/layout use pointer identity with deep fallback.
- `Hash` is FNV-1a over the struct (lookup accelerator only).

## Cache integration

Vulkan `s_pipes` map key is `NativePipeline::Description` (replaces the old GX-packed `PipeKey`). A5o sticky / A5p last-pipe slots and the persistent `VkPipelineCache` are unchanged.

Module cache still keys SPIR-V modules by VSKey/PSKey FNV hashes; seal stores the same FNV into `vsKeyHash` / `psKeyHash`.

## Dynamic state

Viewport/scissor remain dynamic — changing them does not create new pipeline identities.

## Runtime (35s unopt @ ~901 XFB)

Native intern hit/miss tracked as present-log `a7kHit/miss` (70454/50) with `a7kUnique=50`, matching Vulkan `pipes hit/miss`. Sticky A5o remained off under unopt (`pipeStickHit=0`).
