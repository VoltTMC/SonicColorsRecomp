# A7t — Vulkan Target Resolution

## Removed

`RequireSealedPrimaryTarget` (A7s singleton matcher: `MatchesPrimary` + `isPrimaryEfb` + live `s_efbW/H`).

## Replacement

`ResolveSealedTargetAttachments(Target*)`:

1. Require sealed target with `acquired` colour (and depth if present).
2. `LookupAttachment` for exact id+generation (host table).
3. Match backend bind slot (`s_attColorBind` / `s_attDepthBind`) published at EFB create.
4. Return `Img*` pointers for those exact resources.

No path discovers “whatever primary EFB is active now.” Stale sealed targets fail closed.

## Unchanged

- Sync Record→Execute
- Single game EFB images / framebuffer
- XFB present (separate; still blits host EFB colour)
- Pipeline compatibility = formats/samples, not image identity
