# A7t — Render-Target Lifetime

## Retains

- `NativeLifetime::Kind::RenderTarget` — set identity
- `Kind::ColorAttachment` / `Kind::DepthAttachment` — exact `(imageId, generation)`
- Frame clear/EFB commands retain the same attachment kinds

## Rules

- Multiple packets may share one interned `Target*`
- Replacement invalidates old attachment generations (no silent reuse)
- A5q `FenceEpochModel` still governs GPU destroy readiness
- Shutdown: clear binds → `ClearPrimary` → destroy images
- XFB remains outside the EFB target attachment model
