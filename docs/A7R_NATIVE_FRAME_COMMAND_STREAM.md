# A7r — Native Frame Command Stream

**Baseline:** A7q `206c24f`  
**Code:** `runtime/render/native_frame.*`

## Commands

| `CmdKind` | Payload | Source |
|---|---|---|
| `Draw` | `const NativeDrawPacket*` (live for Sync execute) | A7l packet |
| `Clear` | `NativeClearRequest` (by value) | A7e |
| `EfbCopy` | `NativeEfbCopyRequest` (by value) | A7e/A7m |
| `XfbPresent` | `NativeXfbPresentRequest` (by value) | A7e |

Each command carries a sealed `NativeLifetime::RetainTable`. Draw merges full packet retains into the open frame; the command stores a compact marker.

## Execution model

**Record → Execute immediately.** Ordering is explicit in the stream; timing matches pre-A7r Sync call order. XFB present ends the frame (`EndFrame`).
