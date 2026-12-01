# A7f — Native Shader Generation

## Flow (Vulkan)

```
GfxDrawBatch.nativeShader (or FromGxKeys fallback)
  → NativeShader::GenerateVertexGlsl / GeneratePixelGlsl
  → SPIR-V (vkd3d-shader)
  → VkShaderModule cache (A5o/A5p sticky + map; keyed by VSKey/PSKey hash)
  → pipeline cache unchanged
```

The GLSL generator does **not** read `g_gx`, BP registers, or raw GX key bitfields. All bitfield decoding happens in `FromGxKeys`.

## Compatibility wrappers

`GenerateVertexShaderGLSL(VSKey)` / `GeneratePixelShaderGLSL(PSKey)` translate then generate — used by unit tests and parity tools. Production Vulkan uses sealed `batch.nativeShader`.

## Preserved semantics

Vertex transform/lighting/texgen, TEV order/arithmetic, indirect texturing, alpha test, fog, z-texture, dst-alpha, RGBA6 packing — same formulae as A7e GLSL.

## Next step

Retire D3D11 HLSL key consumption when/if D3D is removed; optional IR-keyed module cache (hash `Program` instead of `VSKey`/`PSKey`).
