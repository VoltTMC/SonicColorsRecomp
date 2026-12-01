# A7b — Render Data Lifetime

## Lifecycle (Sync Vulkan path)

```
1. VertexLoader fills FlushVulkan s_verts / s_indices   [builder-owned, mutable]
2. GfxDrawBatch temporarily references that scratch
3. NativeRender_SealDrawBatch
     - copies verts/indices → geom slot S (ping-pong)
     - copies XF → xf snapshot
     - retargets batch pointers to host snapshots
4. VkGx_Draw reads sealed pointers; CopyGeomBytes → frame VB/IB rings
5. SubmitDraw returns  → sealed geom still valid in slot S until reuse
6. Flush may clear s_verts / s_indices                 [scratch freed/reused]
7. Later seals: S⊕1 next; slot S reused on seal N+2
8. GPU: rings owned until frame fence (unchanged A5m/A5q policy)
```

## Validity rules

| Data | Valid while | May mutate source? |
|---|---|---|
| Sealed verts/indices | Until geom slot reuse | Yes |
| Sealed XF | Until next XF seal overwrite (single slot) | Yes |
| VK ring bytes | Until frame-slot fence | N/A |
| Flush scratch | Until Flush clears/rebuilds | N/A after seal |

## What A7b does **not** change

- Sync submission / queue submits / fences / semaphores  
- Draw ordering  
- FIFO, BP, CP, XF register semantics, TEV  
- Texture ownership (still Flush decode scratch + UploadTex)  
- GPU retirement policy  

## Failure lifetime

On geom seal failure, batch geom pointers are nulled before return. No consumer may observe a mix of sealed XF and live unsealed geom from a failed seal via `SubmitDraw` (submit aborted).
