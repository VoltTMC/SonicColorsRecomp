# A7p — Native Shader Resource Layout

**Baseline:** A7o `aa6ddd4`  
**Code:** `runtime/render/native_resource_layout.*`

## Purpose

Describe what a `NativeShader::Program` requires for GPU resources — without GX texture-unit registers, BP structs, guest addresses, or Vulkan handles.

## `NativeResource::Layout`

| Field | Role |
|---|---|
| `schemaVersion` | Currently `1` |
| `slotCount` | Number of set-0 slots (Colors: `4`) |
| `requiredTexMask` | Bits of CIS array indices the Program may sample (from TEV/IND) |
| `slots[]` | Ordered resource requirements |

### Fixed Colors set-0 contract

| Binding | Kind | Stages | Count |
|---|---|---|---|
| 0 | `StorageBuffer` (XF) | Vertex | 1 |
| 1 | `UniformBufferDynamic` (VS) | Vertex | 1 |
| 2 | `UniformBufferDynamic` (PS) | Fragment | 1 |
| 3 | `CombinedImageSampler` | Fragment | 8 |

`FromProgram(program)` always emits this slot table and sets `requiredTexMask` from `program.ps` TEV/IND texmap enables. The layout is **immutable** once interned and associated with a sealed packet.

## Identity

- `operator==` compares schema, mask, and every used slot field.
- `Hash` is an Intern accelerator only; collisions fall through to equality scan.
- `Intern` returns a stable pointer for equal layouts.

## Separation

Layout = requirements. Per-draw values live in `NativeResource::Bindings` (see `A7P_NATIVE_RESOURCE_BINDINGS.md`).
