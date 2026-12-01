# A7t — Native Attachment Resources

**Baseline:** A7s `76111fb`  
**Code:** `runtime/render/native_render_target.*`

## Contract

A sealed `NativeRenderTarget::Target` retains exact `AttachmentRef` values:

| Field | Meaning |
|---|---|
| `imageId` | Stable host attachment identity (`kPrimaryColorImageId` / `kPrimaryDepthImageId`) |
| `generation` | Bumped on replace/resize; stale gens do not resolve |
| `acquired` | Published into the host attachment table |
| `role` | Colour vs depth (independent identities) |

Vulkan resolves attachments by `(imageId, generation)` via `LookupAttachment` + backend binds — not by discovering a globally selected primary EFB.
