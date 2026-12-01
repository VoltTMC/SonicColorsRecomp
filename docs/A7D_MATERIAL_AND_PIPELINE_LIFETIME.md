# A7d — Material and Pipeline Lifetime

```
BP/TEV/XF (g_gx) → BuildVSKey/BuildPSKey + Fill*Constants → GfxDrawBatch values
                         ↓
              NativeRender HostShaderIdentity (shared) + MaterialSlot (ping-pong)
                         ↓
              VkGx: HashKeyBytes / memcmp sticky (A5o/A5p) → VkShaderModule
                         ↓
              PipeKey(vsHash,psHash,blend,depth,cull,…) → VkPipeline
                         ↓
              UBO upload from sealed vs/ps constants
```

| Object | Lifetime |
|---|---|
| Host shader identity | Until LRU prune and unused by either material slot |
| MaterialSlot params | Until slot reuse (seal N+2) |
| VkShaderModule / VkPipeline | Existing VkGx caches + A5p `VkPipelineCache`; unchanged |
| Sticky last-key (A5o/A5p) | Still compares sealed batch keys during Sync draw |

A7d does not change fence, module, or pipeline retirement. It only ensures the keys/constants entering those caches are host-owned snapshots.
