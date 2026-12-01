# A5q — Resource lifetime

## Command buffers / frames

- `kFrames = 3` host-visible VB/IB arenas + fences.
- Drain / soft-submit: `vkWaitForFences` on the drained slot, then (A5q) `WaitAllFrameFences` if retire queues are non-empty, then destroy deferred resources.
- Sticky descriptor / bind state cleared on CB reset (`InvalidateStickyDesc`).

## Deferred destroy

| Resource | Retire path |
|---|---|
| EFB-copy images | `s_efbCopyRetire` → after fence(s) |
| RAM textures (A5q) | `s_texRetire` when content-hash miss replaces a key → after **all** frame-slot fences |
| XF slots | offset ring; not destroyed mid-frame |
| Descriptor sets | pool reset per frame; A4n map cleared on retire |

## A5q present-path ordering fix

Pre-A5q Present ended with:

1. `Vk_WaitLastSubmit()` (swapchain present fence)
2. `RetireEfbCopyEntries()` ← destroyed images
3. wait current draw fence
4. advance `s_frameIdx`

The present fence does **not** imply every draw-slot CB that may still sample a retired image has completed (especially with present-chain overlap). Sampling a destroyed `VkImage` produces flicker / white / missing textured draws without necessarily tripping validation.

A5q order:

1. `Vk_WaitLastSubmit()`
2. wait current draw fence
3. if `s_texRetire` or `s_efbCopyRetire` non-empty → `WaitAllFrameFences()`
4. `RetireEfbCopyEntries()`
5. advance `s_frameIdx`

Drain / soft-submit apply the same all-slot wait before retire when queues are non-empty.

### Deadlock fix (follow-up)

Naive `vkWaitForFences` on every slot hung the GX thread: `EnsureFrameRecording` / SoftSubmit **ResetFences** a slot while its CB is still open (unsignaled, not submitted). Waiting that fence never returns → `unique_xfb` drops to 0.

`s_frameFenceSubmitted[kFrames]` tracks QueueSubmit since the last reset. `WaitAllFrameFences` waits only submitted, non-recording slots.

## Unsafe / disabled

- `SCR_A4N_DESC_CACHE=1` — hang history; default off.
- `SCR_A4N_PRESENT_ASYNC=1` — XFB stream death; default off.
- A4h full-EFB inline queue — DEVICE_LOST; not reintroduced.
- `SCR_A1B_POSE_CAPTURE=1` on Vulkan — GX hang / `unique_xfb=0` within ~10s (A5q harness forces off).

## A5p caches

- Last-key / last-N hold live module/pipeline handles (device-local).
- Persistent `VkPipelineCache` is driver acceleration only; application `PipeKey` still selects objects.
- Invalid UUID / corrupt blob → empty cache fallback.
