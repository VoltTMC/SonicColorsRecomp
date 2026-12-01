# A7p — Vulkan Descriptor Architecture

**Baseline:** A7o `aa6ddd4`  
**Code:** `runtime/gx/vk/vk_gx.cpp`, `runtime/render/native_resource_layout.*`

## Descriptor set layout

At device init, VkGx builds set-0 from `NativeResource::FromProgram(empty)` (Colors fixed 4-slot layout):

- Maps `NativeResource::Kind` → `VkDescriptorType`
- Maps `StageMask` → `VkShaderStageFlags`
- Interns the host layout as `s_a7pDslLayout` for identity checks

No GX register interpretation during DSL creation. Equivalent native layouts share the single Colors DSL / pipeline layout (`s_dsl` / `s_pipeLayout`). A5o/A5p pipeline cache and A7k `NativePipeline::Description` remain authoritative for graphics pipelines.

## Descriptor updates

`VkGx_DrawPacket`:

1. Prefer `packet.resourceBindings.usedMaps` when sealed (else `packet.usedMaps`).
2. Resolve image views / samplers via sealed `packet.tex[]` + A7n/A5q upload cache.
3. Sticky descriptor comparison includes `NativeResource::Bindings` equality (exact; hash is not proof).
4. Native VS/PS UBO bytes still come from A7o `shaderParams` serialization into the dynamic UBO ring.

Vulkan does **not** re-read mutable `g_gx` texture units or BP to decide which maps to bind for a sealed packet.

## Sticky / reuse

`StickyDesc` stores sealed `Bindings` alongside param snapshot and dyn offsets. Equivalent binding tables reuse the sticky set; image or sampler identity changes force an update. Unused CIS slots stay on the white view/nearest sampler without extra host uploads.

## D3D11

Legacy D3D11 path retains GX-shaped bind adapters. It does not consume `NativeResource::Layout` / `Bindings`. Vulkan remains the primary backend.
