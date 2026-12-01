# A7p — Native Draw Resource Bindings

**Baseline:** A7o `aa6ddd4`  
**Code:** `runtime/render/native_resource_layout.*`, `NativeDrawPacket::{resourceLayout,resourceBindings}`

## Purpose

Resolve which host-owned resources satisfy a shader `Layout` for one sealed draw.

## `NativeResource::Bindings`

| Field | Role |
|---|---|
| `layout` | Interned `Layout*` requirements |
| `hasXf` / `hasVsUbo` / `hasPsUbo` | Buffer slots present |
| `usedMaps` | Bitmask of CIS slots with a usable image |
| `tex[8]` | Per-map `ImageBinding` + `SamplerDesc` |
| `sealed` | Set only after successful `BuildBindings` |

Image and sampler identities are independent: same `imageKey`/`contentHash` with different wrap/filter produces unequal bindings.

### ImageBinding

- `imageKey`, `contentHash` — A7c texture image identity
- `efbCopyKey` — non-zero when EFB-copy backed (`efbCopyAddr`)
- `used` — slot populated

### SamplerDesc

Copied from sealed `GfxTexBind` wrap/filter/LOD fields (A7c sampler seal).

## Assembly flow

```
GX tex/material → SealTex/SealMaterial → NativeShader::Program
  → FromProgram → Intern(Layout)
  → BuildBindings(layout, sealed tex[], usedMaps, hasParams)
  → NativeDrawPacket.resourceBindings (immutable)
```

GX mutation after seal cannot change packet bindings. Failed `BuildBindings` clears the packet (`resBindFails`); no partial publish.

## Soft required maps

Unbound maps in `requiredTexMask` remain `used=0`. Vulkan binds the white fallback for those CIS array slots (same pre-A7p behaviour). Mask is advisory for tooling/stats.

## Reuse

Bindings retain identities only — not pixel buffers or A7o parameter blocks. Parameter values stay on `packet.shaderParams`; textures stay on `packet.tex[]` / A7n `nativeUpload`.

## Measured (RTX 3080, ~901 XFB)

| Counter | Value |
|---|---|
| `a7pResLay` | 62960 |
| `a7pResBind` | 62960 |
| `a7pResFail` | 0 |
| `unsup` | 0 |

No FPS claim. Descriptor sticky hit rate unchanged vs A7o baseline for this title-path workload (`descHit/miss=0/N`).
