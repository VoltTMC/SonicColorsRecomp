# A5p — Persistent Vulkan pipeline cache

## Switch

`SCR_A5P_VULKAN_PIPELINE_CACHE_OPT=1` (default **off**).

Optional reset: `SCR_A5P_VULKAN_PIPELINE_CACHE_RESET=1` deletes the on-disk blob and starts empty (still counted as a rejected prior load).

## Storage

Path: `Platform_UserDir()/shadercache_vk/pipeline_cache.bin`

Atomic replace: write `pipeline_cache.bin.tmp`, then `rename`.

Save bound: skip persist if `vkGetPipelineCacheData` exceeds 32 MiB.

Save timing: on shutdown, and at most every 256 presents while dirty (survives `timeout` kills without blocking draws). First-run absence is normal.

## File format

`ScrPipeCacheFileHdr` then raw `vkGetPipelineCacheData` bytes:

| Field | Role |
|---|---|
| `magic` | `"SCRVKPC\0"` |
| `version` | `1` |
| `vendorId` / `deviceId` / `driverVersion` | From `VkPhysicalDeviceProperties` |
| `pipelineCacheUUID` | `props.pipelineCacheUUID` |
| `deviceUUID` | Same UUID on Vulkan 1.0 path (identity field; must match file) |
| `dataSize` | Payload length |

On load:

1. Reject bad magic, version, size, or device identity mismatch.
2. Reject truncated reads.
3. If payload has a `VkPipelineCacheHeaderVersionOne`, require matching vendor/device/UUID.
4. On any failure: start with an empty `VkPipelineCache` (runtime fallback).

Never treat a cache miss as “shader compilation” without `pipeCreateNs` / `shCompileNs` evidence.

## Runtime

When enabled, `VkGx_Init` creates `VkPipelineCache` (optionally seeded). `vkCreateGraphicsPipelines` for GX pipes passes that cache. Blit/copy util pipelines are unchanged (still `VK_NULL_HANDLE` cache).

Destroy path: save (if dirty / used) then `vkDestroyPipelineCache`. Modules and pipelines are never shared across Vulkan devices; caches clear on `VkGx_Shutdown`.

## Prewarming

Not implemented. Profiling after A5o shows warm lookup (hashing) dominates steady-state; cold spikes are infrequent after warmup. Unbounded / async prewarm is out of scope. The pipeline-cache switch covers persistence only.

## Correctness

See `scr_a5p_vulkan_shader_pipeline_cache_test` for header accept/reject cases. Key fidelity is unchanged — cache only accelerates driver pipeline creation for identical `PipeKey` / SPIR-V inputs already selected by the warm path.
