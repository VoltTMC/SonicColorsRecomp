# A7s — Native Render Targets

**Baseline:** A7r `75f0590`  
**Code:** `runtime/render/native_render_target.*`

## Representation

| Type | Role |
|---|---|
| `Compatibility` | Formats + sample count (pipeline key input) |
| `AttachmentRef` | Opaque host image id + generation + size/format |
| `Target` | Sealed immutable colour+depth set (`targetId`, `generation`) |

Primary EFB uses `kPrimaryEfbTargetId`. Vulkan publishes live dims/generation via `PublishPrimary` at EFB create; `SealPrimary` interns an immutable copy for commands.

## Integration

- `NativeDrawPacket::renderTarget`
- `NativeClearRequest::target`
- `NativeEfbCopyRequest::sourceTarget`
- XFB present stays separate (not an EFB target)

GX compatibility seals the target once; Vulkan resolves attachments from the sealed identity and must not read `g_gx` / infer the active EFB.
