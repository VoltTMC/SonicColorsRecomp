# A7o — Parameter Ownership and Lifetime

| Stage | Owner |
|---|---|
| `FillVSConstants` / `FillPSConstants` | Compatibility Flush (reads `g_gx` / BP) |
| `NativeShader::FromLegacyConstants` | SealMaterial → material ping-pong slot |
| `GfxDrawBatch.shaderParams` | Host snapshot after seal |
| `NativeDrawPacket.shaderParams` | Value copy for Vulkan draw |
| `GpuVertexUbo` / `GpuFragmentUbo` in `s_dynUbo` | Per-draw range; retired with frame slot fences |

Multiple draws keep independent parameter values in material slots / packet copies. Sticky descriptor reuse (A5l) compares `Parameters` equality, not live GX state.

Sync submission unchanged. Parameter UBO bytes remain valid until the frame slot fence completes (existing dynUbo lifetime).
