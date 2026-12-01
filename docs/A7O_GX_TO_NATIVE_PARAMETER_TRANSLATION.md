# A7o — GX → Native Parameter Translation

## Flow

```
g_gx XF/BP / TEV konst / tex dims
  → FillVSConstants / FillPSConstants          [renderer.cpp, boundary]
  → VSConstants / PSConstants                  [legacy fill output]
  → NativeShader::FromLegacyConstants          [SealMaterial]
  → NativeShader::Parameters                   [batch + packet]
  → SerializeVertex / SerializeFragment        [VkGx AllocDrawDescriptors]
  → GpuVertexUbo / GpuFragmentUbo → dynUbo
```

## Preserved semantics

- Projection assembly (perspective vs ortho from XF_PROJECTION).
- Depth rescale and viewport flip signs.
- Ambient/material channel colours.
- TEV colour/konst registers, alpha compare refs, dest alpha.
- Texture dimensions for sampling maths.
- Indirect scale/matrix and z-texture bias.
- Fog float/int/colour/range and depth params.

## D3D11

D3D continues to upload `VSConstants`/`PSConstants` from Fill*. Shared conversion helpers exist (`ToLegacyConstants`) but Vulkan does not route through D3D adapters.
