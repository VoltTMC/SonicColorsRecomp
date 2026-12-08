# A176 — Specialised packed decode accepts texMtxIdx

## Change

A161/A171 fast path rejected any VAT with `texMtxIdx`. A176 reads those bytes into
`MatrixIndices` the same way as `DecodeInto`, so skinned/UV-matrix draws stay on
the specialised path. NBT (binormal/tangent) still forces the slow path.

Default still `SCR_A161_DECODE_OPT=1`.
