# A7p — Descriptor Resource Lifetime

**Baseline:** A7o `aa6ddd4`

## Ownership chain

| Resource | Owner | Lifetime |
|---|---|---|
| `Layout` (interned) | `NativeResource` table | Process / until `ResetStats` (tests) |
| `Bindings` on packet | Value-copied into packet / sticky | Packet until GPU consumers finish; sticky until replaced |
| Texture pixels / `nativeUpload` | A7c / A7n host cache | A5q fence-safe retirement |
| Samplers | VkGx sampler cache | Fence-aware; not destroyed while frames reference |
| XF SSBO / dyn UBOs | VkGx rings | Frame-slot retirement |
| Descriptor sets | Frame descriptor pool | Reset per frame / pool recycle |
| `s_dsl` / `s_pipeLayout` | Device lifetime | Destroyed on VkGx teardown after pipelines |

## Guarantees

- A sealed packet retains image/sampler **identities** and sealed `tex[]` through submit; GPU views resolve through host caches that outlive in-flight frames via A5q retirement.
- Sticky descriptors never keep pointers into temporary packet stack fields — they copy `Bindings` by value and hold `VkDescriptorSet` from the frame pool.
- Layout intern pointers remain valid while the process is alive (same contract as A7f Program intern).
- Cache eviction cannot invalidate a packet’s retained sealed `tex[]` / bindings identities for that submit; uploads use the sealed bind data.
- Failed assemble (`BuildBindings` fail) zeroes the packet — no half-published bindings.

## Unchanged Sync

A7p does not add queues, workers, fence/semaphore semantics, or frame scheduling changes. Existing Sync submit and A5q retirement remain the sole lifetime authority.
