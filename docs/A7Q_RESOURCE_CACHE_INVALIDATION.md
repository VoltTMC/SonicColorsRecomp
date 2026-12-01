# A7q — Cache Invalidation vs Destruction

| Event | Lookup | Existing retains | GPU object |
|---|---|---|---|
| Tex content-hash miss | Remove/replace key | Old packet identities remain (sealed `tex[]` / retains) | Old `VkImage` → `s_texRetire` |
| EFB freshness miss | Miss → recopy | Prior EFB consumers use retired queue | Entry → `s_efbCopyRetire` |
| Descriptor sticky clear | Sticky miss | N/A | Sets recycled with pool; images untouched |
| Sampler key change | New sampler object | Independent of image identity (A7c) | Old sampler kept until shutdown (no mid-run eviction) |
| Pipeline/module miss | Create new | Interned IR + A5o/A5p maps hold live modules | Device lifetime / map clear on shutdown |
| `NativeLifetime::Invalidate` | Generation bump | Old `Handle` → `IsLive==false` | Host registry only |

**Invalidation must not imply immediate destruction** of resources still referenced by sealed packets or in-flight CBs.
