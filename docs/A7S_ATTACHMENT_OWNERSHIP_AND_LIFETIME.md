# A7s — Attachment Ownership and Lifetime

## Retention

- Packet assemble retains `NativeLifetime::Kind::RenderTarget` (id = mix(targetId, generation)).
- Clear / EFB frame commands retain the same kind plus existing FrameOp / TexImage markers.
- Multiple packets may share one interned `Target*`; destroying a batch after assemble does not mutate sealed targets.

## Replacement

`PublishPrimary` with a new generation/size bumps live primary. Older sealed `Target*` pointers remain valid and unequal to the new primary (`MatchesPrimary` false). In-flight frames keep their sealed refs until Sync execute completes.

## Retirement

A7q `FenceEpochModel` / A5q all-slot rules unchanged. Invalidating a render-target id bumps generation so old retains go stale; GPU images are destroyed only after fence epochs (Vulkan EFB recreate path + shutdown `ClearPrimary` before `DestroyImg`).

## Shutdown

`VkGx_Shutdown` drains GPU, clears the published primary, then destroys EFB images.
