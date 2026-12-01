# A7f — GX → Native Shader Translation

## Boundary

```
BuildVSKey / BuildPSKey  (compat: read BP/XF into VSKey/PSKey)
        ↓
NativeRender_SealMaterial
        ↓
NativeShader_FromGxKeys(vs,ps) → Program  (decode bitfields → typed IR)
        ↓
NativeShader::Intern(Program) → const Program* on GfxDrawBatch
```

## What is decoded

- Vertex: attrib mask, colour/alpha channel lighting controls, texgen projection/type/src/emboss/dual-tex post
- Pixel: TEV order/combine/ind/konst/swaps, alpha compare, z-texture op, fog mode, pixel format, dst-alpha, late-Z

## What remains GX-shaped (above the IR)

- FIFO / BP / XF decode into `g_gx`
- `VSKey`/`PSKey` construction (compatibility adapter; not consumed by GLSL gen)
- D3D11 HLSL path still uses `VSKey`/`PSKey` directly (`shadergen.cpp`)

## Failures

Impossible stage counts (`numTexGens>8`, `numTevStages>16`, …) fail explicitly (`FromGxKeys` → false).
