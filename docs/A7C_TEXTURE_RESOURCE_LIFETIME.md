# A7c — Texture Resource Lifetime

```
Guest RAM / TMEM  →  decode (optional)  →  Flush s_vkTexMip
                         ↓
              NativeRender host pixel cache  ←── shared by (key, contentHash)
                         ↓
              sealed GfxTexBind.rgba / sampler values
                         ↓
              VkGx UploadTex → staging → VkImage (s_texCache)
                         ↓
              descriptors / frame CB
                         ↓
              A5q: retire images only after all frame-slot fences
```

| Resource | Valid until | Notes |
|---|---|---|
| Guest texels | End of Flush decode | Not referenced after seal |
| Flush `s_vkTexMip` | Next map decode reuse | Must not outlive seal |
| Host pixel cache entry | Evicted when unused by seal slots + LRU cap | Shared; Sync UploadTex copies to staging before return |
| Staging buffer range | Drain / fence of that upload | Unchanged in VkGx |
| VkImage / view | Hash miss retire + all slot fences | A5q |
| VkSampler | Cache clear / shutdown | Independent of image |

Sync submission: NativeRender may reuse/evict host pixel entries only when not referenced by the two seal slots; GPU lifetime is still VkGx’s responsibility.
